package com.phonecam.engine

import android.content.Context
import android.net.wifi.WifiManager
import android.os.Build
import android.os.SystemClock
import android.view.Surface
import com.phonecam.engine.net.DiscoveryResponder
import com.phonecam.engine.net.StreamServer
import com.phonecam.engine.pairing.Pairing
import org.json.JSONObject
import java.net.Inet4Address
import java.net.NetworkInterface

/** Owns capture, encode and network for one streaming run. Frames never cross the JS bridge (D8). */
class StreamEngine(
    private val context: Context,
    private val pairing: Pairing?,
    private val onStatus: (EngineStatus) -> Unit,
) {
    @Volatile var state = EngineState.IDLE
        private set

    /** Receives a stats snapshot once a second while streaming. */
    var statsSink: (StatsSnapshot) -> Unit = {}

    private var camera: CameraController? = null
    private var encoder: VideoEncoder? = null
    private var audio: AudioCapture? = null
    private var server: StreamServer? = null
    private var discovery: DiscoveryResponder? = null
    private var multicastLock: WifiManager.MulticastLock? = null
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
            var enc: VideoEncoder? = null
            val surfaces = arrayListOf<Surface>()
            if (cfg.video) {
                val e = VideoEncoder(
                    cfg.width, cfg.height, cfg.fps, cfg.bitrate,
                    onFrame = { data, pts, flags -> server?.sendVideo(data, pts, flags) },
                    onError = { fail(it) },
                )
                enc = e
                encoder = e
                val encSurface = e.prepare()
                encoderSurface = encSurface
                surfaces += encSurface
                if (preview != null && preview.isValid) {
                    surfaces += preview
                    includedPreview = preview
                }
            }

            val pair = pairing ?: throw IllegalStateException("Not paired. Scan the QR code shown by PhoneCam on your PC first.")
            val srv = StreamServer(
                cfg.port, pair.key, pair.phoneId, pair.pcId,
                helloJson = { StreamConfig.helloJson(cfg) },
                onClientChanged = { connected -> if (connected) encoder?.requestKeyframe() },
                onControl = { j -> if (j.optString("t") == "keyframe") encoder?.requestKeyframe() },
                onError = { fail(it) },
            )
            srv.start()
            server = srv
            startDiscovery(pair, srv.localPort)

            if (cfg.mic) {
                audio = AudioCapture(
                    cfg.noiseSuppressor, cfg.echoCanceler,
                    onBlock = { pcm, pts -> server?.sendAudio(pcm, pts) },
                    onError = { fail(it) },
                ).also { it.start() }
            }

            if (enc != null) {
                enc.start()
                val cam = CameraController(context)
                camera = cam
                cam.open(cfg.cameraId, surfaces, cfg.fps, onReady = { onCameraReady() }, onError = { fail(it) })
            } else {
                onCameraReady()  // voice only: nothing to wait for, the microphone is already running
            }
        } catch (e: Exception) {
            fail(e.message ?: e.javaClass.simpleName)
            throw e
        }
    }

    /** Answers the paired PC's discovery broadcasts. Needs the multicast lock: many phones drop broadcasts without it. */
    private fun startDiscovery(pair: Pairing, tcpPort: Int) {
        try {
            val wm = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
            multicastLock = wm?.createMulticastLock("phonecam:discovery")?.apply { setReferenceCounted(false); acquire() }
        } catch (_: Exception) { /* discovery may still work; the PC can also connect by IP */ }
        try {
            discovery = DiscoveryResponder(pair.pcId, pair.phoneId, tcpPort, Build.MODEL ?: "Android phone")
                .also { it.start() }
        } catch (_: Exception) {
            // Port 47111 in use or no network: not fatal, the PC falls back to the last address.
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
            val enc = encoder  // null for a voice-only stream
            if (enc == null && config?.video != false) return
            val now = SystemClock.elapsedRealtime()
            val dt = (now - lastT) / 1000.0
            val frames = enc?.framesOut?.get() ?: 0L
            val bytes = enc?.bytesOut?.get() ?: 0L
            val s = server
            // A video drop asks for a keyframe so the decoder can resume.
            if (s?.takeKeyframeRequest() == true) enc?.requestKeyframe()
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
        try { discovery?.stop() } catch (_: Exception) { }
        discovery = null
        try { multicastLock?.takeIf { it.isHeld }?.release() } catch (_: Exception) { }
        multicastLock = null
        statsThread?.interrupt()
        statsThread = null
    }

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
