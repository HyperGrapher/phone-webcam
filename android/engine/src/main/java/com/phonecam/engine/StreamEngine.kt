package com.phonecam.engine

import android.content.Context
import android.os.SystemClock
import android.view.Surface
import com.phonecam.engine.net.StreamServer
import org.json.JSONObject
import java.net.Inet4Address
import java.net.NetworkInterface

/** Owns capture, encode and network for one streaming run. Frames never cross the JS bridge (D8). */
class StreamEngine(private val context: Context, private val onStatus: (EngineStatus) -> Unit) {
    @Volatile var state = EngineState.IDLE
        private set

    /** Receives a stats snapshot once a second while streaming. */
    var statsSink: (StatsSnapshot) -> Unit = {}

    private var camera: CameraController? = null
    private var encoder: VideoEncoder? = null
    private var audio: AudioCapture? = null
    private var server: StreamServer? = null
    private var statsThread: Thread? = null
    private var encoderSurface: Surface? = null
    private var includedPreview: Surface? = null
    @Volatile private var config: StreamConfig? = null

    private fun setState(s: EngineState, message: String? = null) {
        state = s
        onStatus(EngineStatus(s, message, localAddress(), config?.port))
    }

    @Synchronized
    fun start(cfg: StreamConfig, preview: Surface?) {
        if (state == EngineState.STARTING || state == EngineState.STREAMING) throw IllegalStateException("Already streaming")
        config = cfg
        setState(EngineState.STARTING)
        try {
            val enc = VideoEncoder(
                cfg.width, cfg.height, cfg.fps, cfg.bitrate,
                onFrame = { data, pts, flags -> server?.sendVideo(data, pts, flags) },
                onError = { fail(it) },
            )
            encoder = enc
            val encSurface = enc.prepare()
            encoderSurface = encSurface
            val surfaces = arrayListOf(encSurface)
            if (preview != null && preview.isValid) {
                surfaces += preview
                includedPreview = preview
            }

            if (cfg.debugPlaintext) {
                // Until pairing exists (M5) the only way to receive the stream is the debug mode.
                server = StreamServer(
                    cfg.port,
                    helloJson = { helloJson(cfg) },
                    onClientChanged = { connected -> if (connected) encoder?.requestKeyframe() },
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

    /** The UI's preview Surface appeared or went away: rebuild the capture session with or without it. */
    @Synchronized
    fun updatePreview(surface: Surface?) {
        val cam = camera ?: return
        val enc = encoderSurface ?: return
        if (state != EngineState.STREAMING) return
        val want = surface?.takeIf { it.isValid }
        if (want === includedPreview) return
        includedPreview = want
        cam.updateSurfaces(listOfNotNull(enc, want)) { fail(it) }
    }

    /** See [PhoneCamEngine.setControl]. */
    fun setControl(name: String, value: Any?): Boolean {
        if (state != EngineState.STREAMING) return false
        return when (name) {
            "keyframe" -> { encoder?.requestKeyframe(); true }
            "bitrate" -> (value as? Number)?.toInt()?.takeIf { it > 0 }?.let { encoder?.setBitrate(it); true } ?: false
            else -> false
        }
    }

    private fun onCameraReady() {
        if (state != EngineState.STARTING) return
        setState(EngineState.STREAMING)
        statsThread = Thread({ statsLoop() }, "phonecam-stats").also { it.start() }
    }

    private fun statsLoop() {
        var lastFrames = 0L
        var lastBytes = 0L
        var lastT = SystemClock.elapsedRealtime()
        while (state == EngineState.STREAMING) {
            try { Thread.sleep(1000) } catch (_: InterruptedException) { return }
            val enc = encoder ?: return
            val now = SystemClock.elapsedRealtime()
            val dt = (now - lastT) / 1000.0
            val frames = enc.framesOut.get()
            val bytes = enc.bytesOut.get()
            val s = server
            // A video drop asks for a keyframe so the decoder can resume.
            if (s?.takeKeyframeRequest() == true) enc.requestKeyframe()
            statsSink(
                StatsSnapshot(
                    fps = (frames - lastFrames) / dt,
                    bitrateKbps = (bytes - lastBytes) * 8 / 1000.0 / dt,
                    clientConnected = s?.connected ?: false,
                    queueMs = s?.queuedMs ?: 0L,
                    droppedVideo = s?.droppedVideo ?: 0L,
                    audioBlocks = audio?.blocks?.get() ?: 0L,
                    framesTotal = frames,
                ),
            )
            lastFrames = frames
            lastBytes = bytes
            lastT = now
        }
    }

    private fun fail(message: String) {
        teardown()
        setState(EngineState.ERROR, message)
    }

    @Synchronized
    fun stop() {
        // In ERROR the failure path has already torn everything down; keep its message visible.
        if (state != EngineState.STARTING && state != EngineState.STREAMING) return
        teardown()
        setState(EngineState.IDLE)
    }

    private fun teardown() {
        // Camera first so nothing writes into the encoder Surface while it is released.
        try { camera?.close() } catch (_: Exception) { }
        camera = null
        try { audio?.stop() } catch (_: Exception) { }
        audio = null
        try { encoder?.stop() } catch (_: Exception) { }
        encoder = null
        encoderSurface = null
        includedPreview = null // the preview Surface belongs to the UI; never released here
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
