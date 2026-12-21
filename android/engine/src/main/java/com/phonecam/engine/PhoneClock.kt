package com.phonecam.engine

/** Timestamps for video and audio, both on the elapsedRealtime clock in microseconds. */
internal object PhoneClock {
    private const val MAX_AGE_US = 1_000_000L
    private const val MAX_AHEAD_US = 100_000L

    /**
     * The capture time of an encoded picture: the camera's timestamp [encoderPtsUs] moved by [offsetUs].
     * A device whose timestamps do not fit that clock gets [nowUs] instead.
     */
    fun videoPtsUs(encoderPtsUs: Long, offsetUs: Long, nowUs: Long): Long {
        val t = encoderPtsUs + offsetUs
        return if (t in (nowUs - MAX_AGE_US)..(nowUs + MAX_AHEAD_US)) t else nowUs
    }

    /** When frame 0 of a recording was captured, from a timestamp of a later frame. */
    fun audioAnchorUs(timestampNs: Long, framePosition: Long, sampleRate: Int): Long =
        timestampNs / 1000 - framePosition * 1_000_000 / sampleRate
}
