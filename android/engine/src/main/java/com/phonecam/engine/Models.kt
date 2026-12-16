package com.phonecam.engine

/** Settings for one streaming run. */
data class StreamConfig(
    val cameraId: String,
    val width: Int,
    val height: Int,
    val fps: Int,
    val bitrate: Int,
    val mic: Boolean,
    val noiseSuppressor: Boolean = true,
    val echoCanceler: Boolean = false,
    val port: Int = 47110,
    /** false = voice only: no camera, no encoder, no picture; needs [mic]. */
    val video: Boolean = true,
) {
    init { require(video || mic) { "A voice-only stream needs the microphone" } }

    /** What the foreground service must declare it is using (camera and/or microphone). */
    val usesCamera: Boolean get() = video
    val usesMic: Boolean get() = mic

    companion object {
        /** A stream that sends only the phone's microphone. */
        fun voiceOnly(noiseSuppressor: Boolean = true, echoCanceler: Boolean = false, port: Int = 47110) =
            StreamConfig("", 0, 0, 0, 0, mic = true, noiseSuppressor = noiseSuppressor, echoCanceler = echoCanceler, port = port, video = false)

        /** The `caps` control message the phone sends first (see protocol/spec.md). */
        fun helloJson(cfg: StreamConfig): String {
            val audio = if (cfg.mic) org.json.JSONObject().put("rate", 48000).put("channels", 1).put("samples", 480) else org.json.JSONObject.NULL
            val j = org.json.JSONObject().put("t", "caps").put("version", 1)
            if (cfg.video) {
                j.put("camera", cfg.cameraId).put("width", cfg.width).put("height", cfg.height)
                    .put("fps", cfg.fps).put("bitrate", cfg.bitrate)
            } else {
                j.put("video", false)
            }
            return j.put("audio", audio).toString()
        }
    }
}

enum class EngineState { IDLE, STARTING, STREAMING, ERROR }

data class EngineStatus(
    val state: EngineState = EngineState.IDLE,
    val message: String? = null,
    val address: String? = null,
    val port: Int? = null,
)

data class StatsSnapshot(
    val fps: Double,
    val bitrateKbps: Double,
    val clientConnected: Boolean,
    val queueMs: Long,
    val droppedVideo: Long,
    val audioBlocks: Long,
    val framesTotal: Long,
)

data class QualityMode(
    val width: Int,
    val height: Int,
    val fps: Int,
    val label: String,
    val bitrate: Int,
    /** Size to give the preview Surface so Camera2 can serve it (same aspect, at most 1280 wide). */
    val previewWidth: Int,
    val previewHeight: Int,
)

data class CameraOption(
    val id: String,
    val facing: String,
    val hardwareLevel: String,
    val sensorOrientation: Int,
    val modes: List<QualityMode>,
)

/** What the phone can do. [diagnostics] is a plain-text dump of the raw camera and encoder reports. */
data class Caps(val encoder: String?, val cameras: List<CameraOption>, val diagnostics: String)
