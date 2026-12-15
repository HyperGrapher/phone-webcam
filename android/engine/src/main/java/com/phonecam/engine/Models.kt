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
    /** DEBUG ONLY (M2-M4): unencrypted, unauthenticated stream. Removed in M5. */
    val debugPlaintext: Boolean = false,
    val port: Int = 47110,
)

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
