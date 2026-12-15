package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameLimits

/**
 * DEBUG-ONLY unencrypted framing used in milestones M2-M4, before pairing exists (M5 removes it).
 * Same header as the real protocol, but the payload is not encrypted and has no GCM tag:
 *
 *   u32 length (= 12 + 8 + body)   u8 type  u8 flags  u16 reserved(0)  u64 seq   i64 pts_us   body
 *
 * See protocol/spec.md, "Debug plaintext mode".
 */
object PlainFraming {
    const val HEADER = FrameLimits.HEADER_SIZE
    const val PTS = FrameLimits.PTS_SIZE
    const val MIN_LENGTH = HEADER + PTS
    const val MAX_LENGTH = FrameLimits.MAX_LENGTH

    fun encode(type: Int, flags: Int, seq: Long, ptsUs: Long, body: ByteArray): ByteArray? {
        val length = HEADER + PTS + body.size
        if (length > MAX_LENGTH) return null
        val out = ByteArray(4 + length)
        putLe(out, 0, length.toLong(), 4)
        out[4] = type.toByte()
        out[5] = flags.toByte()
        putLe(out, 8, seq, 8)
        putLe(out, 4 + HEADER, ptsUs, 8)
        System.arraycopy(body, 0, out, 4 + HEADER + PTS, body.size)
        return out
    }

    internal fun putLe(dst: ByteArray, off: Int, v: Long, n: Int) {
        for (i in 0 until n) dst[off + i] = (v ushr (8 * i)).toByte()
    }

    internal fun getLe(src: ByteArray, off: Int, n: Int): Long {
        var v = 0L
        for (i in n - 1 downTo 0) v = (v shl 8) or (src[off + i].toLong() and 0xFF)
        return v
    }
}

class PlainFrame(val type: Int, val flags: Int, val seq: Long, val ptsUs: Long, val body: ByteArray)

/** Incremental reader for the debug framing; same validation order as the real [com.phonecam.engine.protocol.FrameReader]. */
class PlainFrameReader {
    private var buf = ByteArray(1024)
    private var start = 0
    private var end = 0
    private var expectedSeq = 0L
    var failed = false
        private set

    fun push(data: ByteArray, off: Int = 0, len: Int = data.size) {
        if (failed) return
        if (start == end) { start = 0; end = 0 }
        if (start > 0 && end + len > buf.size) {
            System.arraycopy(buf, start, buf, 0, end - start)
            end -= start
            start = 0
        }
        if (end + len > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, end + len))
        System.arraycopy(data, off, buf, end, len)
        end += len
    }

    fun next(): PlainFrame? {
        if (failed) return null
        if (end - start < 4) return null
        val length = PlainFraming.getLe(buf, start, 4)
        if (length > PlainFraming.MAX_LENGTH || length < PlainFraming.MIN_LENGTH) return fail()
        val total = 4 + length.toInt()
        if (end - start < total) return null
        val h = start + 4
        val type = buf[h].toInt() and 0xFF
        if (type < 1 || type > 5) return fail()
        if (buf[h + 2].toInt() != 0 || buf[h + 3].toInt() != 0) return fail()
        val seq = PlainFraming.getLe(buf, h + 4, 8)
        if (seq != expectedSeq) return fail()
        val f = PlainFrame(
            type, buf[h + 1].toInt() and 0xFF, seq,
            PlainFraming.getLe(buf, h + PlainFraming.HEADER, 8),
            buf.copyOfRange(h + PlainFraming.HEADER + PlainFraming.PTS, start + total),
        )
        expectedSeq++
        start += total
        return f
    }

    private fun fail(): PlainFrame? {
        failed = true
        start = 0
        end = 0
        return null
    }
}
