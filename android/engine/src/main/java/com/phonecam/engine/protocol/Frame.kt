package com.phonecam.engine.protocol

object FrameType {
    const val VIDEO = 1
    const val AUDIO = 2
    const val CONTROL = 3
    const val PING = 4
    const val PONG = 5
}

object FrameFlags {
    const val KEYFRAME = 0x01
    const val CONFIG = 0x02
}

object FrameLimits {
    const val LENGTH_FIELD_SIZE = 4
    const val HEADER_SIZE = 12 // type, flags, reserved(2), seq(8)
    const val PTS_SIZE = 8
    const val MIN_LENGTH = HEADER_SIZE + PTS_SIZE + Crypto.GCM_TAG_SIZE // 36
    const val MAX_LENGTH = 4 * 1024 * 1024
}

/** Key and 4-byte IV prefix for one direction. */
class DirectionKeys(val key: ByteArray, val iv: ByteArray) {
    init {
        require(key.size == 32) { "key must be 32 bytes" }
        require(iv.size == 4) { "iv must be 4 bytes" }
    }
}

class Frame(val type: Int, val flags: Int, val seq: Long, val ptsUs: Long, val body: ByteArray)

enum class FrameError { TOO_LARGE, TOO_SMALL, BAD_TYPE, BAD_RESERVED, BAD_SEQ, AUTH_FAILED }

internal fun makeNonce(keys: DirectionKeys, seq: Long): ByteArray {
    val n = ByteArray(Crypto.GCM_NONCE_SIZE)
    System.arraycopy(keys.iv, 0, n, 0, 4)
    for (i in 0 until 8) n[4 + i] = (seq ushr (8 * i)).toByte()
    return n
}

private fun putLe(dst: ByteArray, off: Int, v: Long, bytes: Int) {
    for (i in 0 until bytes) dst[off + i] = (v ushr (8 * i)).toByte()
}

private fun getLe(src: ByteArray, off: Int, bytes: Int): Long {
    var v = 0L
    for (i in bytes - 1 downTo 0) v = (v shl 8) or (src[off + i].toLong() and 0xFF)
    return v
}

/** Encrypts and frames outgoing messages for one direction. Not thread-safe: use one sender thread. */
class FrameWriter(private val keys: DirectionKeys) {
    var nextSeq: Long = 0
        private set

    /** The wire bytes of the last [sealIntoBuffer]; only the first `n` bytes it returned are valid. */
    var buffer = ByteArray(4096)
        private set

    private val sealer = Crypto.GcmSealer(keys.key)
    private val pts = ByteArray(FrameLimits.PTS_SIZE)

    /**
     * Writes one frame into [buffer] and returns its length, or -1 if it would exceed the size limit.
     * Consumes a seq only on success.
     */
    fun sealIntoBuffer(type: Int, flags: Int, ptsUs: Long, body: ByteArray): Int {
        if (body.size > FrameLimits.MAX_LENGTH) return -1
        val length = FrameLimits.HEADER_SIZE + FrameLimits.PTS_SIZE + body.size + Crypto.GCM_TAG_SIZE
        if (length > FrameLimits.MAX_LENGTH) return -1
        val total = FrameLimits.LENGTH_FIELD_SIZE + length
        // A little spare: some providers want room for a whole block beyond what they write.
        if (buffer.size < total + 32) buffer = ByteArray(maxOf(total + 32, buffer.size * 2))

        putLe(buffer, 0, length.toLong(), 4)
        val h = FrameLimits.LENGTH_FIELD_SIZE
        buffer[h] = type.toByte()
        buffer[h + 1] = flags.toByte()
        buffer[h + 2] = 0
        buffer[h + 3] = 0
        putLe(buffer, h + 4, nextSeq, 8)
        putLe(pts, 0, ptsUs, 8)
        sealer.seal(makeNonce(keys, nextSeq), buffer, h, FrameLimits.HEADER_SIZE, pts, body, buffer, h + FrameLimits.HEADER_SIZE)
        nextSeq++
        return total
    }

    /** Returns wire bytes, or null if the frame would exceed the size limit. */
    fun seal(type: Int, flags: Int, ptsUs: Long, body: ByteArray): ByteArray? {
        val n = sealIntoBuffer(type, flags, ptsUs, body)
        return if (n < 0) null else buffer.copyOf(n)
    }
}

/**
 * Incremental parser for one direction. [push] whatever the socket delivers, then call [next] until it
 * returns null. After [error] is set the reader stays failed and the connection must be closed.
 */
class FrameReader(private val keys: DirectionKeys) {
    private var buf = ByteArray(4096)
    private var start = 0
    private var end = 0
    var expectedSeq: Long = 0
        private set
    var error: FrameError? = null
        private set

    val buffered: Int get() = end - start

    fun push(data: ByteArray, off: Int = 0, len: Int = data.size) {
        if (error != null) return
        if (start == end) {
            start = 0
            end = 0
        }
        if (start > 0 && end + len > buf.size) { // compact consumed bytes
            System.arraycopy(buf, start, buf, 0, end - start)
            end -= start
            start = 0
        }
        if (end + len > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, end + len))
        System.arraycopy(data, off, buf, end, len)
        end += len
    }

    private fun fail(e: FrameError): Frame? {
        error = e
        start = 0
        end = 0
        return null
    }

    /** Returns the next complete frame, or null if more bytes are needed or [error] is set. */
    fun next(): Frame? {
        if (error != null) return null
        val avail = end - start
        if (avail < FrameLimits.LENGTH_FIELD_SIZE) return null

        val length = getLe(buf, start, 4)
        // Reject on the length alone so a hostile peer cannot make us buffer megabytes first.
        if (length > FrameLimits.MAX_LENGTH) return fail(FrameError.TOO_LARGE)
        if (length < FrameLimits.MIN_LENGTH) return fail(FrameError.TOO_SMALL)
        val total = FrameLimits.LENGTH_FIELD_SIZE + length.toInt()
        if (avail < total) return null

        val h = start + FrameLimits.LENGTH_FIELD_SIZE
        val type = buf[h].toInt() and 0xFF
        if (type < 1 || type > 5) return fail(FrameError.BAD_TYPE)
        if (buf[h + 2].toInt() != 0 || buf[h + 3].toInt() != 0) return fail(FrameError.BAD_RESERVED)
        val seq = getLe(buf, h + 4, 8)
        if (seq != expectedSeq) return fail(FrameError.BAD_SEQ)

        val header = buf.copyOfRange(h, h + FrameLimits.HEADER_SIZE)
        val sealed = buf.copyOfRange(h + FrameLimits.HEADER_SIZE, start + total)
        val plain = Crypto.aes256GcmOpen(keys.key, makeNonce(keys, seq), header, sealed)
            ?: return fail(FrameError.AUTH_FAILED)

        val frame = Frame(
            type = type,
            flags = buf[h + 1].toInt() and 0xFF,
            seq = seq,
            ptsUs = getLe(plain, 0, 8),
            body = plain.copyOfRange(FrameLimits.PTS_SIZE, plain.size),
        )
        expectedSeq++
        start += total
        return frame
    }
}
