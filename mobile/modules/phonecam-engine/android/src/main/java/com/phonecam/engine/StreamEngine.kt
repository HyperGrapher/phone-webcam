package com.phonecam.engine

import android.content.Context
import android.graphics.SurfaceTexture
import android.os.SystemClock
import android.view.Surface
import com.phonecam.engine.caps.CapsLogic
import com.phonecam.engine.caps.CapsProbe
import com.phonecam.engine.caps.Dim
import com.phonecam.engine.net.StreamServer
import org.json.JSONObject
import java.net.Inet4Address
import java.net.NetworkInterface

data class StreamConfig(
    val cameraId: String,
    val width: Int,
    val height: Int,
    val fps: Int,
    val bitrate: Int,
    val mic: Boolean,
    val noiseSuppressor: Boolean,
    val echoCanceler: Boolean,
    /** DEBUG ONLY (M2-M4): unencrypted stream. Removed in M5. */
    val debugPlaintext: Boolean,
    val port: Int,
)

/** Owns capture, encode and network for one streaming run. Frames never cross the JS bridge (D8). */
class StreamEngine(private val context: Context, private val emit: (String, Map<String, Any?>) -> Unit) {
    enum class State { IDLE, STARTING, STREAMING, ERROR }

    @Volatile var state = State.IDLE
        private set

    private var camera: CameraController? = null
    private var encoder: VideoEncoder? = null
    private var audio: AudioCapture? = null
    private var server: StreamServer? = null
    private var statsThread: Thread? = null
    private var previewSurface: Surface? = null
    @Volatile private var config: StreamConfig? = null

    private fun setState(s: State, message: String? = null) {
        state = s
        emit(
            "onState",
            mapOf("state" to s.name.lowercase(), "message" to message, "address" to localAddress(), "port" to config?.port),
        )
    }

    @Synchronized
    fun start(cfg: StreamConfig, preview: SurfaceTexture?) {
        if (state == State.STARTING || state == State.STREAMING) throw IllegalStateException("Already streaming")
        config = cfg
        setState(State.STARTING)
        try {
            val enc = VideoEncoder(
                cfg.width, cfg.height, cfg.fps, cfg.bitrate,
                onFrame = { data, pts, flags -> server?.sendVideo(data, pts, flags) },
                onError = { fail(it) },
            )
            encoder = enc
            val surfaces = ArrayList<Surface>()
            surfaces += enc.prepare()

            if (preview != null) {
                val cam = CapsProbe.cameraCaps(context).firstOrNull { it.id == cfg.cameraId }
                val size = if (cam != null) CapsLogic.previewSize(cam, Dim(cfg.width, cfg.height)) else Dim(cfg.width, cfg.height)
                preview.setDefaultBufferSize(size.width, size.height)
                previewSurface = Surface(preview).also { surfaces += it }
            }

            if (cfg.debugPlaintext) {
                // Until pairing exists (M5) the only way to receive the stream is the debug mode.
                server = StreamServer(
                    cfg.port,
                    helloJson = { helloJson(cfg) },
                    onClientChanged = { connected -> if (connected) encoder?.requestKeyframe(); pushStats() },
                    onControl = { j -> if (j.optString("t") == "keyframe") encoder?.requestKeyframe() },
                    onError = { fail(it) },
                ).also { it.start() }
            }

            if (cfg.mic) {
                audio = AudioCapture(
                    cfg.noiseSuppressor, cfg.echoCanceler,
                    onBlock = { pcm, pts -> server?.sendAudio(pcm, pts) },
                    onError = { fail(it) },
                ).also { it.start() }
            }

            enc.start()
            val cam = CameraController(context)
            camera = cam
            cam.open(cfg.cameraId, surfaces, cfg.fps, onReady = { onCameraReady() }, onError = { fail(it) })
        } catch (e: Exception) {
            fail(e.message ?: e.javaClass.simpleName)
            throw e
        }
    }

    private fun onCameraReady() {
        if (state != State.STARTING) return
        setState(State.STREAMING)
        statsThread = Thread({ statsLoop() }, "phonecam-stats").also { it.start() }
    }

    private fun statsLoop() {
        var lastFrames = 0L
        var lastBytes = 0L
        var lastT = SystemClock.elapsedRealtime()
        while (state == State.STREAMING) {
            try { Thread.sleep(1000) } catch (_: InterruptedException) { return }
            val enc = encoder ?: return
            val now = SystemClock.elapsedRealtime()
            val dt = (now - lastT) / 1000.0
            val frames = enc.framesOut.get()
            val bytes = enc.bytesOut.get()
            val s = server
            // A video drop asks for a keyframe so the decoder can resume.
            if (s?.takeKeyframeRequest() == true) enc.requestKeyframe()
            emit(
                "onStats",
                mapOf(
                    "fps" to (frames - lastFrames) / dt,
                    "bitrateKbps" to (bytes - lastBytes) * 8 / 1000.0 / dt,
                    "client" to (s?.connected ?: false),
                    "queueMs" to (s?.queuedMs ?: 0L),
                    "droppedVideo" to (s?.droppedVideo ?: 0L),
                    "audioBlocks" to (audio?.blocks?.get() ?: 0L),
                    "framesTotal" to frames,
                ),
            )
            lastFrames = frames
            lastBytes = bytes
            lastT = now
        }
    }

    private fun pushStats() = Unit

    private fun fail(message: String) {
        teardown()
        setState(State.ERROR, message)
    }

    @Synchronized
    fun stop() {
        if (state == State.IDLE) return
        teardown()
        setState(State.IDLE)
    }

    private fun teardown() {
        // Camera first so nothing writes into the encoder Surface while it is released.
        try { camera?.close() } catch (_: Exception) { }
        camera = null
        try { audio?.stop() } catch (_: Exception) { }
        audio = null
        try { encoder?.stop() } catch (_: Exception) { }
        encoder = null
        try { previewSurface?.release() } catch (_: Exception) { }
        previewSurface = null
        try { server?.stop() } catch (_: Exception) { }
        server = null
        statsThread?.interrupt()
        statsThread = null
    }

    private fun helloJson(cfg: StreamConfig): String = JSONObject()
        .put("t", "caps")
        .put("version", 1)
        .put("debugPlaintext", true)
        .put("camera", cfg.cameraId)
        .put("width", cfg.width).put("height", cfg.height).put("fps", cfg.fps)
        .put("bitrate", cfg.bitrate)
        .put("audio", if (cfg.mic) JSONObject().put("rate", 48000).put("channels", 1).put("samples", 480) else JSONObject.NULL)
        .toString()

    companion object {
        /** First private IPv4 address, preferring Wi-Fi; null when offline. */
        fun localAddress(): String? = try {
            NetworkInterface.getNetworkInterfaces().toList()
                .filter { it.isUp && !it.isLoopback }
                .sortedBy { if (it.name.startsWith("wlan")) 0 else 1 }
                .flatMap { it.inetAddresses.toList() }
                .filterIsInstance<Inet4Address>()
                .firstOrNull { it.isSiteLocalAddress }?.hostAddress
        } catch (e: Exception) {
            null
        }
    }
}
