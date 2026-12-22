package com.phonecam.engine

import android.content.Context
import android.content.Intent
import android.os.Build
import android.view.Surface
import com.phonecam.engine.caps.CapsProbe
import com.phonecam.engine.pairing.Pairing
import com.phonecam.engine.pairing.PairingQr
import com.phonecam.engine.pairing.PairingStore
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.concurrent.TimeUnit

/**
 * Public API of the engine (plain Kotlin, no UI framework). The UI collects [state] and [stats]; capture,
 * encode and network run inside [StreamService], so streaming survives the screen going off.
 */
object PhoneCamEngine {
    private val _state = MutableStateFlow(EngineStatus())
    private val _stats = MutableStateFlow<StatsSnapshot?>(null)

    val state: StateFlow<EngineStatus> = _state.asStateFlow()
    val stats: StateFlow<StatsSnapshot?> = _stats.asStateFlow()

    /** Who this phone is paired with. Never carries the key. */
    data class PairingInfo(val pcName: String)

    private val _pairing = MutableStateFlow<PairingInfo?>(null)
    val pairingState: StateFlow<PairingInfo?> = _pairing.asStateFlow()

    @Volatile private var store: PairingStore? = null

    private fun store(context: Context): PairingStore =
        store ?: synchronized(this) { store ?: PairingStore(context.applicationContext).also { store = it } }

    /** Call once at app start so [pairingState] is filled in. */
    fun initialize(context: Context) {
        _pairing.value = store(context).load()?.let { PairingInfo(it.pcName) }
    }

    /**
     * Pairs with the PC whose QR text this is; a new code replaces the old pairing and restarts a running
     * stream. Returns null on success, else what to tell the user.
     */
    fun pair(context: Context, qrText: String): String? {
        val qr = PairingQr.parse(qrText)
            ?: return "That is not a PhoneCam pairing code. Show the code from the PC app's Pair phone window."
        try {
            store(context).save(qr)
        } catch (e: Exception) {
            return "This phone could not store the pairing key (${e.javaClass.simpleName}). Restart the phone and try again."
        }
        _pairing.value = PairingInfo(qr.pcName)
        val running = pendingConfig
        if (activeEngine != null && running != null) { // the running stream still expects the old PC
            stop(context)
            start(context, running)
        }
        return null
    }

    fun unpair(context: Context) {
        stop(context)
        store(context).clear()
        _pairing.value = null
    }

    internal fun pairing(context: Context): Pairing? = store(context).load()

    /** Read the camera and encoder capabilities. Needs no permission. */
    fun caps(context: Context): Caps = CapsProbe.probe(context)

    /** Starts the foreground service, which starts capture. Camera (and mic if requested) permission must be granted. */
    fun start(context: Context, config: StreamConfig) {
        pendingConfig = config
        val intent = Intent(context, StreamService::class.java).setAction(StreamService.ACTION_START)
        if (Build.VERSION.SDK_INT >= 26) context.startForegroundService(intent) else context.startService(intent)
    }

    fun stop(context: Context) {
        if (activeEngine == null) { // nothing runs (the service died): do not stay "live" for ever
            if (_state.value.isLive()) publish(EngineStatus())
            return
        }
        context.startService(Intent(context, StreamService::class.java).setAction(StreamService.ACTION_STOP))
    }

    /**
     * Live controls. Supported now: "keyframe" (any value), "bitrate" (Int bits/s). Camera controls (focus, zoom,
     * torch, exposure, stabilisation, mirror) arrive in M9. Returns false if the control is unknown or not streaming.
     */
    fun setControl(name: String, value: Any?): Boolean = activeEngine?.setControl(name, value) ?: false

    /** Called by the UI when its preview SurfaceView has a valid Surface (null when it goes away). */
    fun setPreviewSurface(surface: Surface?) {
        previewSurface = surface
        val applied = activeEngine?.updatePreview(surface)
        // A Surface that is going away must be out of the camera session before surfaceDestroyed returns.
        if (surface == null) {
            try { applied?.await(500, TimeUnit.MILLISECONDS) } catch (_: InterruptedException) { }
        }
    }

    // ---- internals shared with StreamService / StreamEngine ----
    @Volatile internal var pendingConfig: StreamConfig? = null
    @Volatile internal var activeEngine: StreamEngine? = null
    @Volatile internal var previewSurface: Surface? = null

    internal fun publish(status: EngineStatus) { _state.value = status }
    internal fun publish(stats: StatsSnapshot?) { _stats.value = stats }

    private fun EngineStatus.isLive() = state == EngineState.STARTING || state == EngineState.STREAMING
}
