package com.phonecam.engine

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class StreamConfigTest {
    private val video = StreamConfig("0", 1920, 1080, 30, 8_000_000, mic = true)

    @Test fun videoHelloCarriesTheCameraMode() {
        val j = JSONObject(StreamConfig.helloJson(video))
        assertEquals("caps", j.getString("t"))
        assertEquals(1920, j.getInt("width"))
        assertFalse(j.has("video"))
        assertEquals(48000, j.getJSONObject("audio").getInt("rate"))
    }

    @Test fun voiceOnlyHelloHasNoPictureAndRequiresAudio() {
        val cfg = StreamConfig.voiceOnly()
        assertFalse(cfg.video)
        assertFalse(cfg.usesCamera)
        assertTrue(cfg.usesMic)
        val j = JSONObject(StreamConfig.helloJson(cfg))
        assertFalse(j.getBoolean("video"))
        assertFalse(j.has("width"))
        assertEquals(480, j.getJSONObject("audio").getInt("samples"))
    }

    @Test fun voiceOnlyWithoutMicIsRejected() {
        try {
            StreamConfig("", 0, 0, 0, 0, mic = false, video = false)
            fail("a stream with neither picture nor sound must not be created")
        } catch (_: IllegalArgumentException) {
        }
    }

    @Test fun videoWithoutMicStillSendsNullAudio() {
        val j = JSONObject(StreamConfig.helloJson(video.copy(mic = false)))
        assertTrue(j.isNull("audio"))
    }
}
