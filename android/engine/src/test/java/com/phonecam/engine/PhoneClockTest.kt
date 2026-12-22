package com.phonecam.engine

import com.phonecam.engine.pairing.PairingStore
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class PhoneClockTest {
    @Test
    fun videoPtsIsTheCameraTimeMovedToElapsedRealtime() {
        assertEquals(9_960_000L, PhoneClock.videoPtsUs(9_960_000, 0, 10_000_000))
        assertEquals(9_960_000L, PhoneClock.videoPtsUs(4_960_000, 5_000_000, 10_000_000))
    }

    @Test
    fun timestampsFromAnotherClockAreReplaced() {
        assertEquals(10_000_000L, PhoneClock.videoPtsUs(1_000, 0, 10_000_000))
        assertEquals(10_000_000L, PhoneClock.videoPtsUs(20_000_000, 0, 10_000_000))
    }

    @Test
    fun audioAnchorIsTheTimeOfTheFirstFrame() {
        assertEquals(1_000_000L, PhoneClock.audioAnchorUs(1_500_000_000, 24_000, 48_000))
    }

    @Test
    fun storedIdsAndKeysMustHaveTheirExactLength() {
        assertNotNull(PairingStore.sized(ByteArray(16), PairingStore.ID_SIZE))
        assertNull(PairingStore.sized(ByteArray(15), PairingStore.ID_SIZE))
        assertNull(PairingStore.sized(ByteArray(0), PairingStore.KEY_SIZE))
    }
}
