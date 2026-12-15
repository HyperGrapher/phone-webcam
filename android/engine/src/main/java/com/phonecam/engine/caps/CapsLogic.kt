package com.phonecam.engine.caps

/** Pure capability maths (no Android classes) so it is unit tested on the host. */

data class Dim(val width: Int, val height: Int) {
    val aspect: Double get() = width.toDouble() / height
}

data class FpsRange(val lower: Int, val upper: Int)

data class Mode(val cameraId: String, val width: Int, val height: Int, val fps: Int) {
    val label: String get() = "${labelHeight(height)}p$fps"

    private fun labelHeight(h: Int) = if (h == 2160) 2160 else h
}

/** What Camera2 reports for one camera. */
class CameraCaps(
    val id: String,
    val facing: String, // "back" | "front" | "external"
    val hardwareLevel: String,
    val sensorOrientation: Int,
    /** Sizes usable as SurfaceTexture/MediaCodec output. */
    val sizes: List<Dim>,
    val aeRanges: List<FpsRange>,
    /** Minimum frame duration in ns for a size; null if unknown. */
    val minFrameDurationNs: (Dim) -> Long?,
)

/** What the H.264 encoder reports. */
interface EncoderLimits {
    fun supports(width: Int, height: Int, fps: Int): Boolean
    val bitrateRange: IntRange
}

object CapsLogic {
    /** Sizes we are willing to offer (16:9 first, plus 4:3 for older sensors). */
    val CANDIDATE_SIZES = listOf(
        Dim(3840, 2160), Dim(2560, 1440), Dim(1920, 1080), Dim(1280, 720), Dim(960, 540), Dim(640, 360),
        Dim(1440, 1080), Dim(1280, 960), Dim(640, 480),
    )
    val CANDIDATE_FPS = listOf(30, 60)

    /** Only combinations that both the camera and the encoder report are offered (decision D11). */
    fun modes(cam: CameraCaps, enc: EncoderLimits): List<Mode> {
        val out = ArrayList<Mode>()
        for (size in CANDIDATE_SIZES) {
            if (size !in cam.sizes) continue
            for (fps in CANDIDATE_FPS) {
                if (pickFpsRange(cam.aeRanges, fps) == null) continue
                val minDur = cam.minFrameDurationNs(size)
                // 5% slack: 30 fps sensors report 33_333_333 ns, 60 fps ones 16_666_666 ns.
                if (minDur != null && minDur > 1_000_000_000L / fps * 1.05) continue
                if (!enc.supports(size.width, size.height, fps)) continue
                out += Mode(cam.id, size.width, size.height, fps)
            }
        }
        return out
    }

    /** Why each candidate size/fps was offered or not; shown in the app's diagnostics so odd phones can be debugged. */
    fun explain(cam: CameraCaps, enc: EncoderLimits): List<String> {
        val out = ArrayList<String>()
        for (size in CANDIDATE_SIZES) {
            if (size !in cam.sizes) { out += "${size.width}x${size.height}: camera does not list this size"; continue }
            for (fps in CANDIDATE_FPS) {
                val tag = "${size.width}x${size.height}@$fps"
                val minDur = cam.minFrameDurationNs(size)
                out += when {
                    pickFpsRange(cam.aeRanges, fps) == null -> "$tag: no AE fps range reaches $fps"
                    minDur != null && minDur > 1_000_000_000L / fps * 1.05 ->
                        "$tag: camera min frame duration ${minDur / 1000} us is too slow"
                    !enc.supports(size.width, size.height, fps) -> "$tag: encoder does not support it"
                    else -> "$tag: offered"
                }
            }
        }
        return out
    }

    /** Best AE target range for [fps]: exact [fps,fps], else upper == fps with the highest lower, else smallest upper above. */
    fun pickFpsRange(ranges: List<FpsRange>, fps: Int): FpsRange? {
        ranges.firstOrNull { it.lower == fps && it.upper == fps }?.let { return it }
        ranges.filter { it.upper == fps }.maxByOrNull { it.lower }?.let { return it }
        return ranges.filter { it.upper > fps && it.lower <= fps }.minByOrNull { it.upper }
    }

    /** About 0.12 bits per pixel per frame, clamped to what the encoder accepts. */
    fun defaultBitrate(width: Int, height: Int, fps: Int, range: IntRange): Int {
        val raw = (width.toLong() * height * fps * 0.12).toLong().coerceIn(Int.MIN_VALUE.toLong(), Int.MAX_VALUE.toLong()).toInt()
        return raw.coerceIn(range.first, range.last)
    }

    /** Preview size: same aspect as the video, widest at or below [maxWidth]; falls back to the video size. */
    fun previewSize(cam: CameraCaps, video: Dim, maxWidth: Int = 1280): Dim {
        val same = cam.sizes.filter { Math.abs(it.aspect - video.aspect) < 0.01 && it.width <= maxWidth }
        return same.maxByOrNull { it.width } ?: video
    }
}
