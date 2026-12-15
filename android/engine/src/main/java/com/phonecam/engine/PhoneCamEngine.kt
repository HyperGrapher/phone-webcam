package com.phonecam.engine

import android.content.Context
import android.content.Intent
import android.os.Build
import android.view.Surface
import com.phonecam.engine.caps.CapsProbe
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Public API of the engine (plain Kotlin, no UI framework). The UI collects [state] and [stats]; capture,
 * encode and network run inside [StreamService], so streaming survives the screen going off.
 */
object PhoneCamEngine {
    private val _state = MutableStateFlow(EngineStatus())
    private val _stats = MutableStateFlow<StatsSnapshot?>(null)

    val state: StateFlow<EngineStatus> = _state.asStateFlow()
    val stats: StateFlow<StatsSnapshot?> = _stats.asStateFlow()

    /** Read the camera and encoder capabilities. Needs no permission. */
    fun caps(context: Context): Caps = CapsProbe.probe(context)

    /** Starts the foreground service, which starts capture. Camera (and mic if requested) permission must be granted. */
    fun start(context: Context, config: StreamConfig) {
        pendingConfig = config
        val intent = Intent(context, StreamService::class.java).setAction(StreamService.ACTION_START)
        if (Build.VERSION.SDK_INT >= 26) context.startForegroundService(intent) else context.startService(intent)
    }

    fun stop(context: Context) {
        if (!_state.value.isLive()) return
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
        activeEngine?.updatePreview(surface)
    }

    // ---- internals shared with StreamService / StreamEngine ----
    @Volatile internal var pendingConfig: StreamConfig? = null
    @Volatile internal var activeEngine: StreamEngine? = null
    @Volatile internal var previewSurface: Surface? = null

    internal fun publish(status: EngineStatus) { _state.value = status }
    internal fun publish(stats: StatsSnapshot?) { _stats.value = stats }

    private fun EngineStatus.isLive() = state == EngineState.STARTING || state == EngineState.STREAMING
}
