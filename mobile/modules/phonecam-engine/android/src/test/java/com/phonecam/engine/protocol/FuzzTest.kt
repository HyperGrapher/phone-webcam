package com.phonecam.engine.protocol

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Deterministic fuzz-style tests: random lengths, truncation, bit flips, garbage. Must never crash. */
class FuzzTest {
    private val keys = DirectionKeys(ByteArray(32) { (it * 3 + 1).toByte() }, byteArrayOf(1, 2, 3, 4))

    private fun makeStream(rng: Rng, count: Int): ByteArray {
        val w = FrameWriter(keys)
        var all = ByteArray(0)
        repeat(count) {
            val body = ByteArray(rng.below(600)) { rng.next().toByte() }
            all += w.seal(1 + rng.below(5), rng.below(4), rng.next(), body)!!
        }
        return all
    }

    private fun feed(r: FrameReader, data: ByteArray, rng: Rng): Int {
        var frames = 0
        var off = 0
        while (off < data.size) {
            val n = minOf(1 + rng.below(97), data.size - off)
            r.push(data, off, n)
            off += n
            while (r.next() != null) frames++
            if (r.error != null) break
        }
        return frames
    }

    @Test
    fun randomChunkingDecodesEveryFrame() {
        val rng = Rng(1)
        repeat(40) {
            val count = 1 + rng.below(12)
            val r = FrameReader(keys)
            assertEquals(count, feed(r, makeStream(rng, count), rng))
            assertNull(r.error)
        }
    }

    @Test
    fun truncatedStreamsNeverError() {
        val rng = Rng(2)
        val stream = makeStream(rng, 6)
        var cut = 0
        while (cut < stream.size) {
            val r = FrameReader(keys)
            r.push(stream, 0, cut)
            while (r.next() != null) { /* drain */ }
            assertNull(r.error)
            cut += 1 + rng.below(40)
        }
    }

    @Test
    fun anySingleBitFlipIsRejected() {
        val rng = Rng(3)
        val wire = FrameWriter(keys).seal(FrameType.VIDEO, FrameFlags.KEYFRAME, 1234, ByteArray(200) { 0x5A })!!
        var i = 0
        while (i < wire.size) {
            val bad = wire.copyOf()
            bad[i] = (bad[i].toInt() xor (1 shl rng.below(8))).toByte()
            val r = FrameReader(keys)
            r.push(bad)
            assertNull(r.next())
            if (i >= FrameLimits.LENGTH_FIELD_SIZE) assertNotNull(r.error)
            i += 1 + rng.below(3)
        }
    }

    @Test
    fun randomLengthFieldsAndGarbage() {
        val rng = Rng(4)
        repeat(2000) {
            val data = ByteArray(4 + rng.below(80)) { rng.next().toByte() }
            val r = FrameReader(keys)
            r.push(data)
            assertNull(r.next())
            assertTrue(r.buffered <= data.size)
        }
        repeat(300) {
            val data = ByteArray(rng.below(3000)) { rng.next().toByte() }
            assertEquals(0, feed(FrameReader(keys), data, rng))
        }
    }

    @Test
    fun randomHandshakeMessagesAreRejected() {
        val rng = Rng(6)
        val key = ByteArray(32) { 7 }
        val id = ByteArray(16)
        val nonce = ByteArray(32)
        repeat(500) { i ->
            val data = ByteArray(rng.below(120)) { rng.next().toByte() }
            if (i % 3 == 0 && data.size >= 6) {
                "PCAM".forEachIndexed { k, c -> data[k] = c.code.toByte() }
                data[4] = 1
                data[5] = 0
            }
            val ph = PhoneHandshake(key, id, nonce)
            ph.onHello(data)
            assertTrue(!ph.complete)
            ph.onAuth(data)
            assertTrue(!ph.complete)
            val pc = PcHandshake(key, id, nonce)
            assertNotNull(pc.onHelloAck(data).error)
            assertTrue(!pc.complete)
        }
    }
}
