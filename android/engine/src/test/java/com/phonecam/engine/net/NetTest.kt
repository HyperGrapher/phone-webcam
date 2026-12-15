package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameFlags
import com.phonecam.engine.protocol.FrameType
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class OutQueueTest {
    private var now = 0L
    private fun q() = OutQueue(videoMaxAgeMs = 150, audioMaxAgeMs = 500, clockMs = { now })
    private val key = FrameFlags.KEYFRAME

    @Test
    fun fifoWhenHealthy() {
        val q = q()
        q.offer(FrameType.VIDEO, key, 1, byteArrayOf(1))
        q.offer(FrameType.AUDIO, 0, 2, byteArrayOf(2))
        assertEquals(1L, q.take()!!.ptsUs)
        assertEquals(2L, q.take()!!.ptsUs)
    }

    @Test
    fun staleVideoDropsUntilNextKeyframeAndAsksForOne() {
        val q = q()
        q.offer(FrameType.VIDEO, key, 1, byteArrayOf())
        now = 200
        q.offer(FrameType.VIDEO, 0, 2, byteArrayOf())    // oldest video is 200 ms old: drop + wait for key
        q.offer(FrameType.VIDEO, 0, 3, byteArrayOf())    // still waiting
        assertEquals(2L, q.droppedVideo)
        assertTrue(q.takeKeyframeRequest())
        assertFalse(q.takeKeyframeRequest())
        q.offer(FrameType.VIDEO, key, 4, byteArrayOf())  // a keyframe is always accepted
        q.offer(FrameType.VIDEO, 0, 5, byteArrayOf())    // age of oldest (200 ms) is still stale
        assertEquals(3L, q.droppedVideo)
        assertEquals(1L, q.take()!!.ptsUs)
        assertEquals(4L, q.take()!!.ptsUs)
    }

    @Test
    fun audioAndControlSurviveVideoPressure() {
        val q = q()
        q.offer(FrameType.VIDEO, key, 1, byteArrayOf())
        now = 400
        q.offer(FrameType.AUDIO, 0, 2, byteArrayOf())
        q.offer(FrameType.CONTROL, 0, 3, byteArrayOf())
        q.offer(FrameType.PONG, 0, 4, byteArrayOf())
        assertEquals(0L, q.droppedAudio)
        repeat(4) { assertNotNull(q.take()) }
    }

    @Test
    fun audioDroppedOnlyBeyondHalfSecond() {
        val q = q()
        q.offer(FrameType.AUDIO, 0, 1, byteArrayOf())
        now = 499
        q.offer(FrameType.AUDIO, 0, 2, byteArrayOf())
        assertEquals(0L, q.droppedAudio)
        now = 600
        q.offer(FrameType.AUDIO, 0, 3, byteArrayOf())
        assertEquals(1L, q.droppedAudio)
    }

    @Test
    fun closeUnblocksTake() {
        val q = q()
        var result: Outgoing? = Outgoing(0, 0, 0, byteArrayOf(), 0)
        val t = Thread { result = q.take() }
        t.start()
        Thread.sleep(50)
        q.close()
        t.join(1000)
        assertNull(result)
        assertNotNull(q.queuedMs())
    }
}
