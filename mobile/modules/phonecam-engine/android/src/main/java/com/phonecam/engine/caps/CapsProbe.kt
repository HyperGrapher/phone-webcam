package com.phonecam.engine.caps

import android.content.Context
import android.graphics.ImageFormat
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import org.json.JSONArray
import org.json.JSONObject

/** Reads Camera2 and MediaCodec capabilities and offers only combinations both support. */
object CapsProbe {
    private const val MIME = MediaFormat.MIMETYPE_VIDEO_AVC

    class Encoder(val name: String, private val caps: MediaCodecInfo.VideoCapabilities) : EncoderLimits {
        override fun supports(width: Int, height: Int, fps: Int): Boolean = try {
            caps.areSizeAndRateSupported(width, height, fps.toDouble())
        } catch (e: IllegalArgumentException) {
            false
        }

        override val bitrateRange: IntRange get() = caps.bitrateRange.lower..caps.bitrateRange.upper
    }

    /** Prefers a hardware AVC encoder (D7); falls back to any encoder. Null if the device has none. */
    fun findEncoder(): Encoder? {
        val infos = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos
            .filter { it.isEncoder && it.supportedTypes.any { t -> t.equals(MIME, true) } }
        val chosen = infos.firstOrNull { !isSoftware(it.name) } ?: infos.firstOrNull() ?: return null
        val vc = chosen.getCapabilitiesForType(MIME).videoCapabilities ?: return null
        return Encoder(chosen.name, vc)
    }

    private fun isSoftware(name: String): Boolean {
        val n = name.lowercase()
        return n.startsWith("omx.google.") || n.startsWith("c2.android.") || n.contains("sw")
    }

    fun cameraCaps(context: Context): List<CameraCaps> {
        val mgr = context.getSystemService(Context.CAMERA_SERVICE) as CameraManager
        return mgr.cameraIdList.mapNotNull { id ->
            try {
                val ch = mgr.getCameraCharacteristics(id)
                val map = ch.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP) ?: return@mapNotNull null
                if (!map.outputFormatsContainsPrivate()) return@mapNotNull null
                val sizes = (map.getOutputSizes(SurfaceTexture::class.java) ?: emptyArray()).map { Dim(it.width, it.height) }
                if (sizes.isEmpty()) return@mapNotNull null
                val ae = (ch.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES) ?: emptyArray())
                    .map { FpsRange(it.lower, it.upper) }
                CameraCaps(
                    id = id,
                    facing = when (ch.get(CameraCharacteristics.LENS_FACING)) {
                        CameraCharacteristics.LENS_FACING_BACK -> "back"
                        CameraCharacteristics.LENS_FACING_FRONT -> "front"
                        else -> "external"
                    },
                    hardwareLevel = when (ch.get(CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL)) {
                        CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_FULL -> "full"
                        CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_LIMITED -> "limited"
                        CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_LEGACY -> "legacy"
                        3 -> "level_3" // INFO_SUPPORTED_HARDWARE_LEVEL_3 (API 24)
                        else -> "unknown"
                    },
                    sensorOrientation = ch.get(CameraCharacteristics.SENSOR_ORIENTATION) ?: 0,
                    sizes = sizes,
                    aeRanges = ae,
                    minFrameDurationNs = { d ->
                        try {
                            map.getOutputMinFrameDuration(SurfaceTexture::class.java, android.util.Size(d.width, d.height))
                                .takeIf { it > 0 }
                        } catch (e: IllegalArgumentException) {
                            null
                        }
                    },
                )
            } catch (e: Exception) {
                null // a camera that cannot be read is simply not offered
            }
        }
    }

    private fun android.hardware.camera2.params.StreamConfigurationMap.outputFormatsContainsPrivate(): Boolean =
        outputFormats.any { it == ImageFormat.PRIVATE || it == ImageFormat.YUV_420_888 || it == ImageFormat.JPEG } ||
            getOutputSizes(SurfaceTexture::class.java)?.isNotEmpty() == true

    /** JSON: { encoder, cameras: [{id, facing, hardwareLevel, sensorOrientation, modes: [...]}] }. */
    fun toJson(context: Context): String {
        val enc = findEncoder()
        val root = JSONObject()
        root.put("encoder", enc?.name ?: JSONObject.NULL)
        val cams = JSONArray()
        if (enc != null) {
            for (cam in cameraCaps(context)) {
                val modes = CapsLogic.modes(cam, enc)
                if (modes.isEmpty()) continue
                cams.put(
                    JSONObject()
                        .put("id", cam.id)
                        .put("facing", cam.facing)
                        .put("hardwareLevel", cam.hardwareLevel)
                        .put("sensorOrientation", cam.sensorOrientation)
                        .put(
                            "modes",
                            JSONArray(
                                modes.map {
                                    JSONObject()
                                        .put("width", it.width).put("height", it.height).put("fps", it.fps)
                                        .put("label", it.label)
                                        .put("bitrate", CapsLogic.defaultBitrate(it.width, it.height, it.fps, enc.bitrateRange))
                                },
                            ),
                        ),
                )
            }
        }
        root.put("cameras", cams)
        return root.toString()
    }
}
