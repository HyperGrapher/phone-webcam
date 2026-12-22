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
    private var requests = 0
    private fun q() = OutQueue(videoMaxAgeMs = 150, audioMaxAgeMs = 500, onKeyframeNeeded = { requests++ }, clockMs = { now })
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
    fun aStallAsksForOneKeyframeWhichEndsTheWait() {
        val q = q()
        q.offer(FrameType.VIDEO, key, 1, byteArrayOf())
        var pts = 2L
        for (t in 200L..500L step 33) { // the writer is stuck for 300 ms
            now = t
            q.offer(FrameType.VIDEO, 0, pts++, byteArrayOf())
        }
        assertEquals(1, requests)
        q.offer(FrameType.VIDEO, key, 100, byteArrayOf()) // replaces the stale video
        q.offer(FrameType.VIDEO, 0, 101, byteArrayOf())   // and the stream goes on
        assertEquals(100L, q.take()!!.ptsUs)
        assertEquals(101L, q.take()!!.ptsUs)
        assertEquals(1, requests)
    }

    @Test
    fun aLongWaitAsksAgainAfterHalfASecond() {
        val q = q()
        q.offer(FrameType.VIDEO, key, 1, byteArrayOf())
        for (t in listOf(200L, 400L, 699L, 700L)) {
            now = t
            q.offer(FrameType.VIDEO, 0, t, byteArrayOf())
        }
        assertEquals(2, requests)
    }

    @Test
    fun controlAndPongOvertakeMedia() {
        val q = q()
        q.offer(FrameType.VIDEO, key, 1, byteArrayOf())
        q.offer(FrameType.AUDIO, 0, 2, byteArrayOf())
        q.offer(FrameType.PONG, 0, 3, byteArrayOf())
        q.offer(FrameType.CONTROL, 0, 4, byteArrayOf())
        assertEquals(listOf(3L, 4L, 1L, 2L), List(4) { q.take()!!.ptsUs })
    }

    @Test
    fun theQueueIsCappedInBytes() {
        val q = OutQueue(maxBytes = 1000, onKeyframeNeeded = { requests++ }, clockMs = { now })
        q.offer(FrameType.VIDEO, key, 1, ByteArray(600))
        q.offer(FrameType.VIDEO, 0, 2, ByteArray(600)) // too much: video goes, until a keyframe
        q.offer(FrameType.VIDEO, 0, 3, ByteArray(1))
        assertEquals(1, requests)
        assertEquals(3L, q.droppedVideo)
        q.offer(FrameType.VIDEO, key, 4, ByteArray(600))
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
    fun theOldestAudioIsDroppedBeyondHalfASecond() {
        val q = q()
        q.offer(FrameType.AUDIO, 0, 1, byteArrayOf())
        now = 499
        q.offer(FrameType.AUDIO, 0, 2, byteArrayOf())
        assertEquals(0L, q.droppedAudio)
        now = 600
        q.offer(FrameType.AUDIO, 0, 3, byteArrayOf())
        assertEquals(1L, q.droppedAudio)
        assertEquals(2L, q.take()!!.ptsUs)
        assertEquals(3L, q.take()!!.ptsUs)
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
