package com.phonecam.engine

import android.annotation.SuppressLint
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.media.audiofx.AcousticEchoCanceler
import android.media.audiofx.NoiseSuppressor
import android.os.SystemClock
import java.util.concurrent.atomic.AtomicLong

/** AudioRecord VOICE_COMMUNICATION, 48 kHz mono s16, delivered in 10 ms (960 byte) blocks (F9, D6). */
class AudioCapture(
    private val noiseSuppressor: Boolean,
    private val echoCanceler: Boolean,
    private val onBlock: (pcm: ByteArray, ptsUs: Long) -> Unit,
    private val onError: (String) -> Unit,
) {
    companion object {
        const val SAMPLE_RATE = 48_000
        const val BLOCK_SAMPLES = 480
        const val BLOCK_BYTES = BLOCK_SAMPLES * 2
    }

    private var record: AudioRecord? = null
    private var thread: Thread? = null
    private var ns: NoiseSuppressor? = null
    private var aec: AcousticEchoCanceler? = null
    @Volatile private var running = false
    val blocks = AtomicLong()

    @SuppressLint("MissingPermission") // the JS layer requests RECORD_AUDIO before start
    fun start() {
        val minBuf = AudioRecord.getMinBufferSize(SAMPLE_RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        if (minBuf <= 0) throw IllegalStateException("48 kHz mono capture is not supported")
        val rec = AudioRecord(
            MediaRecorder.AudioSource.VOICE_COMMUNICATION, SAMPLE_RATE,
            AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT,
            maxOf(minBuf * 2, BLOCK_BYTES * 8),
        )
        if (rec.state != AudioRecord.STATE_INITIALIZED) {
            rec.release()
            throw IllegalStateException("Microphone could not be opened")
        }
        if (noiseSuppressor && NoiseSuppressor.isAvailable()) ns = NoiseSuppressor.create(rec.audioSessionId)?.also { it.enabled = true }
        if (echoCanceler && AcousticEchoCanceler.isAvailable()) aec = AcousticEchoCanceler.create(rec.audioSessionId)?.also { it.enabled = true }
        record = rec
        rec.startRecording()
        running = true
        thread = Thread({ loop(rec) }, "phonecam-audio").also {
            it.priority = Thread.MAX_PRIORITY
            it.start()
        }
    }

    private fun loop(rec: AudioRecord) {
        while (running) {
            val buf = ByteArray(BLOCK_BYTES)
            var got = 0
            while (got < BLOCK_BYTES && running) {
                val n = rec.read(buf, got, BLOCK_BYTES - got)
                if (n < 0) {
                    if (running) onError("Microphone read failed ($n)")
                    return
                }
                got += n
            }
            if (!running) return
            blocks.incrementAndGet()
            // The block just ended now; it started 10 ms ago. Same clock as video.
            onBlock(buf, SystemClock.elapsedRealtimeNanos() / 1000 - 10_000)
        }
    }

    fun stop() {
        running = false
        try { record?.stop() } catch (_: Exception) { }
        thread?.join(500)
        thread = null
        try { ns?.release() } catch (_: Exception) { }
        try { aec?.release() } catch (_: Exception) { }
        ns = null
        aec = null
        try { record?.release() } catch (_: Exception) { }
        record = null
    }
}
