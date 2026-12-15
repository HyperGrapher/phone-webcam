package com.phonecam.engine

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import android.view.Surface
import com.phonecam.engine.caps.CapsProbe
import com.phonecam.engine.protocol.FrameFlags
import java.util.concurrent.atomic.AtomicLong

/**
 * H.264 Baseline hardware encoder fed by a Surface (decisions D7, D8). Output is Annex-B access units;
 * SPS/PPS are prepended to every keyframe and flagged (architecture 3.2).
 */
class VideoEncoder(
    private val width: Int,
    private val height: Int,
    private val fps: Int,
    private val bitrate: Int,
    private val onFrame: (data: ByteArray, ptsUs: Long, flags: Int) -> Unit,
    private val onError: (String) -> Unit,
) {
    private var codec: MediaCodec? = null
    private var thread: HandlerThread? = null
    @Volatile private var config: ByteArray? = null
    val framesOut = AtomicLong()
    val bytesOut = AtomicLong()

    /** Configures the encoder and returns its input Surface. Call [start] after the camera session is wired. */
    fun prepare(): Surface {
        val name = CapsProbe.findEncoder()?.name ?: throw IllegalStateException("No H.264 encoder on this device")
        val c = MediaCodec.createByCodecName(name)
        val format = baseFormat()
        try {
            c.configure(withProfile(format), null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
        } catch (e: Exception) {
            // Some encoders reject an explicit profile; the default is Baseline-compatible for most.
            c.reset()
            c.configure(baseFormat(), null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
        }
        val t = HandlerThread("phonecam-encoder").also { it.start() }
        thread = t
        c.setCallback(callback, Handler(t.looper))
        codec = c
        return c.createInputSurface()
    }

    fun start() {
        codec?.start()
    }

    private fun baseFormat(): MediaFormat {
        val f = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height)
        f.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
        f.setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
        f.setInteger(MediaFormat.KEY_FRAME_RATE, fps)
        f.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2) // keyframe every 2 s (F8)
        f.setInteger(MediaFormat.KEY_PRIORITY, 0) // realtime (API 23)
        val caps = encoderCaps()
        if (caps?.isBitrateModeSupported(MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR) == true) {
            f.setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR)
        } else if (caps?.isBitrateModeSupported(MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_VBR) == true) {
            f.setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_VBR)
        }
        return f
    }

    private fun encoderCaps(): MediaCodecInfo.EncoderCapabilities? = try {
        val name = CapsProbe.findEncoder()?.name
        android.media.MediaCodecList(android.media.MediaCodecList.REGULAR_CODECS).codecInfos
            .firstOrNull { it.name == name }
            ?.getCapabilitiesForType(MediaFormat.MIMETYPE_VIDEO_AVC)?.encoderCapabilities
    } catch (e: Exception) {
        null
    }

    private fun withProfile(f: MediaFormat): MediaFormat {
        f.setInteger(MediaFormat.KEY_PROFILE, MediaCodecInfo.CodecProfileLevel.AVCProfileBaseline)
        return f
    }

    fun setBitrate(bps: Int) {
        val b = Bundle()
        b.putInt(MediaCodec.PARAMETER_KEY_VIDEO_BITRATE, bps)
        try { codec?.setParameters(b) } catch (_: IllegalStateException) { }
    }

    fun requestKeyframe() {
        val b = Bundle()
        b.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
        try { codec?.setParameters(b) } catch (_: IllegalStateException) { }
    }

    fun stop() {
        val c = codec
        codec = null
        try { c?.stop() } catch (_: Exception) { }
        try { c?.release() } catch (_: Exception) { }
        thread?.quitSafely()
        thread = null
    }

    private val callback = object : MediaCodec.Callback() {
        override fun onInputBufferAvailable(codec: MediaCodec, index: Int) = Unit // Surface input

        override fun onOutputBufferAvailable(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
            try {
                val buf = codec.getOutputBuffer(index)
                if (buf != null && info.size > 0) {
                    buf.position(info.offset)
                    buf.limit(info.offset + info.size)
                    val data = ByteArray(info.size)
                    buf.get(data)
                    if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) {
                        config = data
                    } else {
                        val key = info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0
                        val cfg = config
                        val out: ByteArray
                        var flags = 0
                        if (key) {
                            flags = FrameFlags.KEYFRAME
                            if (cfg != null) {
                                out = cfg + data
                                flags = flags or FrameFlags.CONFIG
                            } else {
                                out = data
                            }
                        } else {
                            out = data
                        }
                        framesOut.incrementAndGet()
                        bytesOut.addAndGet(out.size.toLong())
                        // Phone monotonic clock in microseconds (shared with audio).
                        onFrame(out, SystemClock.elapsedRealtimeNanos() / 1000, flags)
                    }
                }
            } finally {
                try { codec.releaseOutputBuffer(index, false) } catch (_: IllegalStateException) { }
            }
        }

        override fun onError(codec: MediaCodec, e: MediaCodec.CodecException) {
            this@VideoEncoder.onError("Encoder error: ${e.diagnosticInfo}")
        }

        override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) = Unit
    }
}
