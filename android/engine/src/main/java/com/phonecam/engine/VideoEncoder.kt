package com.phonecam.engine

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.SystemClock
import android.view.Surface
import com.phonecam.engine.caps.CapsProbe
import com.phonecam.engine.protocol.FrameFlags
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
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
    /** elapsedRealtime minus the clock of the camera's timestamps, microseconds. */
    private val ptsOffsetUs: Long = 0,
) {
    private var codec: MediaCodec? = null
    private var thread: HandlerThread? = null
    @Volatile private var stopped = false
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
            try {
                c.reset()
                c.configure(baseFormat(), null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            } catch (second: Exception) {
                c.release()
                throw second
            }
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

    /** Stops on the encoder's own thread, so no output callback is running on a released codec. */
    fun stop() {
        stopped = true
        val c = codec
        codec = null
        val t = thread
        thread = null
        val release = Runnable {
            try { c?.stop() } catch (_: Exception) { }
            try { c?.release() } catch (_: Exception) { }
        }
        val done = CountDownLatch(1)
        if (t != null && t.looper != Looper.myLooper() && Handler(t.looper).post { release.run(); done.countDown() }) {
            try { done.await(2, TimeUnit.SECONDS) } catch (_: InterruptedException) { }
        } else {
            release.run()
        }
        t?.quitSafely()
    }

    private val callback = object : MediaCodec.Callback() {
        override fun onInputBufferAvailable(codec: MediaCodec, index: Int) = Unit // Surface input

        override fun onOutputBufferAvailable(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
            if (stopped) return
            try {
                val buf = codec.getOutputBuffer(index)
                if (buf != null && info.size > 0) {
                    buf.position(info.offset)
                    buf.limit(info.offset + info.size)
                    if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) {
                        config = ByteArray(info.size).also { buf.get(it) }
                    } else {
                        val key = info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0
                        // SPS/PPS and the keyframe go into one array, copied once.
                        val cfg = if (key) config else null
                        val prefix = cfg?.size ?: 0
                        val out = ByteArray(prefix + info.size)
                        cfg?.copyInto(out)
                        buf.get(out, prefix, info.size)
                        var flags = 0
                        if (key) flags = FrameFlags.KEYFRAME
                        if (cfg != null) flags = flags or FrameFlags.CONFIG
                        framesOut.incrementAndGet()
                        bytesOut.addAndGet(out.size.toLong())
                        // When the camera took the picture, on the clock audio and pong use.
                        onFrame(out, PhoneClock.videoPtsUs(info.presentationTimeUs, ptsOffsetUs, SystemClock.elapsedRealtimeNanos() / 1000), flags)
                    }
                }
            } catch (_: IllegalStateException) {
                if (!stopped) this@VideoEncoder.onError("Encoder stopped unexpectedly")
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
