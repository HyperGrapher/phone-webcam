package com.phonecam.engine.caps

import android.content.Context
import android.graphics.ImageFormat
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import com.phonecam.engine.CameraOption
import com.phonecam.engine.Caps
import com.phonecam.engine.QualityMode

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

        fun describe(): String {
            val sb = StringBuilder("  max size ${caps.supportedWidths.upper}x${caps.supportedHeights.upper}, bitrate ${caps.bitrateRange.lower}..${caps.bitrateRange.upper}")
            for ((w, h) in listOf(1920 to 1080, 1280 to 720, 3840 to 2160)) {
                try {
                    sb.append("\n  ${w}x$h frame rates: ${caps.getSupportedFrameRatesFor(w, h)}")
                } catch (e: IllegalArgumentException) {
                    sb.append("\n  ${w}x$h: not supported")
                }
            }
            return sb.toString()
        }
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
                // What the camera can feed an encoder; not every phone answers for MediaCodec.
                val forCodec = map.getOutputSizes(MediaCodec::class.java)
                val target: Class<*> = if (forCodec.isNullOrEmpty()) SurfaceTexture::class.java else MediaCodec::class.java
                val sizes = (map.getOutputSizes(target) ?: emptyArray()).map { Dim(it.width, it.height) }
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
                            map.getOutputMinFrameDuration(target, android.util.Size(d.width, d.height))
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

    /** Cameras, the modes both camera and encoder support, and a plain-text diagnostics dump. */
    fun probe(context: Context): Caps {
        val enc = findEncoder()
        val all = cameraCaps(context)
        val cams = ArrayList<CameraOption>()
        val diag = StringBuilder()
        diag.appendLine("Android ${android.os.Build.VERSION.RELEASE} (API ${android.os.Build.VERSION.SDK_INT}), ${android.os.Build.MANUFACTURER} ${android.os.Build.MODEL}")
        diag.appendLine("H.264 encoder: ${enc?.name ?: "none"}")
        enc?.let { diag.appendLine(it.describe()) }
        for (cam in all) {
            diag.appendLine()
            diag.appendLine("Camera ${cam.id} (${cam.facing}, ${cam.hardwareLevel}, sensor ${cam.sensorOrientation} deg)")
            diag.appendLine("  sizes: " + cam.sizes.joinToString(" ") { "${it.width}x${it.height}" })
            diag.appendLine("  AE fps ranges: " + cam.aeRanges.joinToString(" ") { "[${it.lower},${it.upper}]" })
            if (enc != null) {
                cam.let { CapsLogic.explain(it, enc) }.forEach { diag.appendLine("  $it") }
                val modes = CapsLogic.modes(cam, enc)
                if (modes.isEmpty()) continue
                cams += CameraOption(
                    cam.id, cam.facing, cam.hardwareLevel, cam.sensorOrientation,
                    modes.map {
                        val p = CapsLogic.previewSize(cam, Dim(it.width, it.height))
                        QualityMode(
                            it.width, it.height, it.fps, it.label,
                            CapsLogic.defaultBitrate(it.width, it.height, it.fps, enc.bitrateRange), p.width, p.height,
                        )
                    },
                )
            }
        }
        return Caps(enc?.name, cams, diag.toString())
    }
}
