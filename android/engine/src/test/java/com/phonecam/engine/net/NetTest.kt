package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameFlags
import com.phonecam.engine.protocol.FrameType
import com.phonecam.engine.protocol.Rng
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PlainFramingTest {
    @Test
    fun roundTripChunked() {
        val frames = (0 until 5).map { i -> PlainFraming.encode(FrameType.VIDEO, i and 3, i.toLong(), -i.toLong(), ByteArray(i * 50) { it.toByte() })!! }
        val all = frames.reduce { a, b -> a + b }
        for (chunk in listOf(all.size, 1, 13)) {
            val r = PlainFrameReader()
            var n = 0
            var off = 0
            while (off < all.size) {
                val c = minOf(chunk, all.size - off)
                r.push(all, off, c)
                off += c
                while (true) {
                    val f = r.next() ?: break
                    assertEquals(n.toLong(), f.seq)
                    assertEquals(-n.toLong(), f.ptsUs)
                    assertEquals(n * 50, f.body.size)
                    n++
                }
            }
            assertEquals(5, n)
            assertFalse(r.failed)
        }
    }

    @Test
    fun layoutMatchesSpec() {
        val w = PlainFraming.encode(3, 0, 1, 2, byteArrayOf(9))!!
        assertArrayEquals(byteArrayOf(21, 0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 9), w)
    }

    @Test
    fun rejectsBadInput() {
        fun fails(b: ByteArray) = PlainFrameReader().also { it.push(b); it.next() }.failed
        assertTrue(fails(byteArrayOf(0, 0, 0, 0)))                                // too small
        assertTrue(fails(byteArrayOf(0, 0, 0x50, 0)))                             // > 4 MiB
        val good = PlainFraming.encode(1, 0, 0, 0, ByteArray(0))!!
        assertTrue(fails(good.copyOf().also { it[4] = 9 }))                       // bad type
        assertTrue(fails(good.copyOf().also { it[6] = 1 }))                       // reserved
        assertTrue(fails(PlainFraming.encode(1, 0, 5, 0, ByteArray(0))!!))        // wrong first seq
    }

    @Test
    fun garbageNeverCrashes() {
        val rng = Rng(9)
        repeat(300) {
            val r = PlainFrameReader()
            r.push(ByteArray(rng.below(500)) { rng.next().toByte() })
            while (r.next() != null) { }
        }
    }
}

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
