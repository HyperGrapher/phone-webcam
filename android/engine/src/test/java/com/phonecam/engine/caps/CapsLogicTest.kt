package com.phonecam.engine.caps

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CapsLogicTest {
    private class Enc(val max: Dim, val maxFps: Int = 60, override val bitrateRange: IntRange = 64_000..60_000_000) : EncoderLimits {
        override fun supports(width: Int, height: Int, fps: Int) =
            width <= max.width && height <= max.height && fps <= maxFps
    }

    // Shaped like the S7 Edge rear camera: 4K30 and 1080p/720p at 30 and 60.
    private fun s7Rear() = CameraCaps(
        id = "0", facing = "back", hardwareLevel = "full", sensorOrientation = 90,
        sizes = listOf(Dim(4032, 3024), Dim(3840, 2160), Dim(1920, 1080), Dim(1280, 720), Dim(640, 480), Dim(176, 144)),
        aeRanges = listOf(FpsRange(15, 15), FpsRange(24, 24), FpsRange(30, 30), FpsRange(15, 30), FpsRange(60, 60), FpsRange(30, 60)),
        minFrameDurationNs = { d -> if (d.width >= 3840) 33_333_333L else 16_666_666L },
    )

    @Test
    fun offersOnlyCombinationsBothSidesReport() {
        val labels = CapsLogic.modes(s7Rear(), Enc(Dim(3840, 2160))).map { it.label }
        assertEquals(listOf("2160p30", "1080p30", "1080p60", "720p30", "720p60", "480p30", "480p60"), labels)
    }

    @Test
    fun encoderLimitsRemoveModes() {
        val labels = CapsLogic.modes(s7Rear(), Enc(Dim(1920, 1080), maxFps = 30)).map { it.label }
        assertEquals(listOf("1080p30", "720p30", "480p30"), labels)
    }

    @Test
    fun cameraWithoutSixtyRangeDoesNotOfferSixty() {
        val cam = CameraCaps("1", "front", "limited", 270, listOf(Dim(1920, 1080)), listOf(FpsRange(15, 30)), { null })
        assertEquals(listOf("1080p30"), CapsLogic.modes(cam, Enc(Dim(3840, 2160))).map { it.label })
    }

    @Test
    fun slowFrameDurationRemovesMode() {
        val cam = CameraCaps("0", "back", "full", 90, listOf(Dim(3840, 2160)), listOf(FpsRange(30, 60)), { 33_333_333L })
        assertEquals(listOf("2160p30"), CapsLogic.modes(cam, Enc(Dim(3840, 2160))).map { it.label })
    }

    @Test
    fun fpsRangePreference() {
        val r = listOf(FpsRange(15, 30), FpsRange(30, 30), FpsRange(24, 30), FpsRange(30, 60))
        assertEquals(FpsRange(30, 30), CapsLogic.pickFpsRange(r, 30))
        assertEquals(FpsRange(30, 60), CapsLogic.pickFpsRange(r, 60))
        assertEquals(FpsRange(24, 30), CapsLogic.pickFpsRange(listOf(FpsRange(15, 30), FpsRange(24, 30)), 30))
        assertEquals(FpsRange(30, 60), CapsLogic.pickFpsRange(listOf(FpsRange(30, 60)), 30))
        assertNull(CapsLogic.pickFpsRange(listOf(FpsRange(15, 24)), 30))
    }

    @Test
    fun bitrateIsClampedToEncoder() {
        assertEquals(7_464_960, CapsLogic.defaultBitrate(1920, 1080, 30, 64_000..60_000_000))
        assertEquals(10_000_000, CapsLogic.defaultBitrate(3840, 2160, 30, 64_000..10_000_000))
        assertEquals(64_000, CapsLogic.defaultBitrate(16, 16, 1, 64_000..10_000_000))
    }

    @Test
    fun previewSizeKeepsAspectAndCapsWidth() {
        val cam = s7Rear()
        assertEquals(Dim(1280, 720), CapsLogic.previewSize(cam, Dim(3840, 2160)))
        assertEquals(Dim(1280, 720), CapsLogic.previewSize(cam, Dim(1920, 1080)))
        assertEquals(Dim(640, 480), CapsLogic.previewSize(cam, Dim(640, 480)))
        assertEquals(Dim(2000, 1000), CapsLogic.previewSize(cam, Dim(2000, 1000))) // nothing matches: fall back
        assertTrue(Mode("0", 1280, 720, 60).label == "720p60")
    }

    @Test
    fun explainSaysWhyAModeIsMissing() {
        val cam = CameraCaps("1", "back", "limited", 90, listOf(Dim(1920, 1080)), listOf(FpsRange(15, 30)), { null })
        val lines = CapsLogic.explain(cam, Enc(Dim(1920, 1080)))
        assertTrue(lines.any { it == "1920x1080@30: offered" })
        assertTrue(lines.any { it == "1920x1080@60: no AE fps range reaches 60" })
        assertTrue(lines.any { it == "3840x2160: camera does not list this size" })
    }
}
