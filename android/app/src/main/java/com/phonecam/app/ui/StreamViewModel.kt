package com.phonecam.app.ui

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.phonecam.engine.CameraOption
import com.phonecam.engine.Caps
import com.phonecam.engine.PhoneCamEngine
import com.phonecam.engine.QualityMode
import com.phonecam.engine.StreamConfig
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

data class StreamUi(
    val loading: Boolean = true,
    val caps: Caps? = null,
    val camera: CameraOption? = null,
    val mode: QualityMode? = null,
    val mic: Boolean = true,
    /** DEBUG ONLY until pairing exists (M5). */
    val debugPlaintext: Boolean = false,
    val loadError: String? = null,
)

class StreamViewModel(app: Application) : AndroidViewModel(app) {
    private val _ui = MutableStateFlow(StreamUi())
    val ui: StateFlow<StreamUi> = _ui.asStateFlow()
    val engine = PhoneCamEngine.state
    val stats = PhoneCamEngine.stats

    init {
        viewModelScope.launch {
            try {
                val caps = withContext(Dispatchers.Default) { PhoneCamEngine.caps(getApplication()) }
                val cam = caps.cameras.firstOrNull { it.facing == "back" } ?: caps.cameras.firstOrNull()
                _ui.update { it.copy(loading = false, caps = caps, camera = cam, mode = defaultMode(cam)) }
            } catch (e: Exception) {
                _ui.update { it.copy(loading = false, loadError = "Could not read the camera: ${e.message}") }
            }
        }
    }

    fun selectCamera(c: CameraOption) = _ui.update { it.copy(camera = c, mode = defaultMode(c)) }
    fun selectMode(m: QualityMode) = _ui.update { it.copy(mode = m) }
    fun setMic(on: Boolean) = _ui.update { it.copy(mic = on) }
    fun setDebugPlaintext(on: Boolean) = _ui.update { it.copy(debugPlaintext = on) }

    fun start() {
        val s = _ui.value
        val cam = s.camera ?: return
        val mode = s.mode ?: return
        PhoneCamEngine.start(
            getApplication(),
            StreamConfig(cam.id, mode.width, mode.height, mode.fps, mode.bitrate, s.mic, debugPlaintext = s.debugPlaintext),
        )
    }

    fun stop() = PhoneCamEngine.stop(getApplication())

    private fun defaultMode(cam: CameraOption?): QualityMode? =
        cam?.modes?.firstOrNull { it.height == 1080 && it.width == 1920 && it.fps == 30 } ?: cam?.modes?.firstOrNull()
}
