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
    /** Voice only: send just the microphone, no camera. */
    val voiceOnly: Boolean = false,
    /** Show the camera live view on this screen. Off by default: it costs battery and is rarely needed. */
    val showPreview: Boolean = false,
    val loadError: String? = null,
    /** The stream was started without sound because the microphone permission was refused. */
    val micRefused: Boolean = false,
)

class StreamViewModel(app: Application) : AndroidViewModel(app) {
    private val _ui = MutableStateFlow(StreamUi())
    val ui: StateFlow<StreamUi> = _ui.asStateFlow()
    val engine = PhoneCamEngine.state
    val stats = PhoneCamEngine.stats
    val pairing = PhoneCamEngine.pairingState

    private val prefs = app.getSharedPreferences("stream_ui", android.content.Context.MODE_PRIVATE)

    init {
        _ui.update {
            it.copy(
                mic = prefs.getBoolean("mic", true),
                voiceOnly = prefs.getBoolean("voice_only", false),
                showPreview = prefs.getBoolean("show_preview", false),
            )
        }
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
    fun setMic(on: Boolean) {
        prefs.edit().putBoolean("mic", on).apply()
        _ui.update { it.copy(mic = on) }
    }

    fun setVoiceOnly(on: Boolean) {
        prefs.edit().putBoolean("voice_only", on).apply()
        _ui.update { it.copy(voiceOnly = on) }
    }

    fun setShowPreview(on: Boolean) {
        prefs.edit().putBoolean("show_preview", on).apply()
        _ui.update { it.copy(showPreview = on) }
    }

    fun start() {
        val s = _ui.value
        if (s.voiceOnly) {
            PhoneCamEngine.start(getApplication(), StreamConfig.voiceOnly())
            return
        }
        val cam = s.camera ?: return
        val mode = s.mode ?: return
        val granted = getApplication<Application>().checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) ==
            android.content.pm.PackageManager.PERMISSION_GRANTED
        _ui.update { it.copy(micRefused = s.mic && !granted) }
        PhoneCamEngine.start(
            getApplication(),
            StreamConfig(cam.id, mode.width, mode.height, mode.fps, mode.bitrate, s.mic && granted),
        )
    }

    fun stop() = PhoneCamEngine.stop(getApplication())

    private fun defaultMode(cam: CameraOption?): QualityMode? =
        cam?.modes?.firstOrNull { it.height == 1080 && it.width == 1920 && it.fps == 30 } ?: cam?.modes?.firstOrNull()
}
