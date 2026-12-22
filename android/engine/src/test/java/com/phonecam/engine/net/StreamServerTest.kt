package com.phonecam.engine.net

import com.phonecam.engine.protocol.Frame
import com.phonecam.engine.protocol.FrameFlags
import com.phonecam.engine.protocol.FrameReader
import com.phonecam.engine.protocol.FrameType
import com.phonecam.engine.protocol.FrameWriter
import com.phonecam.engine.protocol.HandshakeSizes
import com.phonecam.engine.protocol.PcHandshake
import com.phonecam.engine.protocol.SessionKeys
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.InputStream
import java.net.InetAddress
import java.net.Socket
import java.util.concurrent.atomic.AtomicInteger

/** Real loopback sockets, a Kotlin PC client: handshake, frames, and the session rules. */
class StreamServerTest {
    private val pairKey = ByteArray(32) { (it + 1).toByte() }
    private val pcId = ByteArray(16) { (it + 100).toByte() }
    private val phoneId = ByteArray(16) { (it + 50).toByte() }
    private val changes = AtomicInteger()
    private val liveCount = AtomicInteger()
    private var server: StreamServer? = null

    private fun newServer(idleMs: Int = 5000): StreamServer = StreamServer(
        0, pairKey, phoneId, pcId,
        helloJson = { """{"t":"caps"}""" },
        onClientChanged = { c -> changes.incrementAndGet(); liveCount.addAndGet(if (c) 1 else -1) },
        onControl = { },
        onError = { },
        idleTimeoutMs = idleMs,
        clockUs = { 123456789L },
    ).also { it.start(); server = it }

    @After fun tearDown() { server?.stop() }

    private class Pc(val sock: Socket, val keys: SessionKeys) {
        val reader = FrameReader(keys.recv(true))
        val writer = FrameWriter(keys.send(true))
        private val buf = ByteArray(65536)
        fun send(type: Int, ptsUs: Long, body: ByteArray = ByteArray(0)) {
            sock.getOutputStream().write(writer.seal(type, 0, ptsUs, body)!!)
        }
        fun next(): Frame {
            while (true) {
                reader.next()?.let { return it }
                val n = sock.getInputStream().read(buf)
                check(n > 0) { "closed" }
                reader.push(buf, 0, n)
            }
        }
    }

    private fun readAll(i: InputStream, n: Int): ByteArray {
        val b = ByteArray(n); var o = 0
        while (o < n) { val r = i.read(b, o, n - o); if (r < 0) throw java.io.EOFException(); o += r }
        return b
    }

    /** Returns a connected PC, or null when the phone refused the handshake. */
    private fun connect(port: Int, key: ByteArray = pairKey, id: ByteArray = pcId): Pc? {
        val s = Socket(InetAddress.getLoopbackAddress(), port)
        s.soTimeout = 3000
        return try {
            val hs = PcHandshake(key, id, ByteArray(32) { 7 })
            s.getOutputStream().write(hs.hello())
            val auth = hs.onHelloAck(readAll(s.getInputStream(), HandshakeSizes.HELLO_ACK))
            if (auth.error != null) { s.close(); return null }
            s.getOutputStream().write(auth.output!!)
            Pc(s, hs.keys!!)
        } catch (_: java.io.IOException) {
            s.close(); null
        }
    }

    private fun waitFor(what: String, cond: () -> Boolean) {
        val end = System.currentTimeMillis() + 3000
        while (!cond()) { check(System.currentTimeMillis() < end) { "timeout: $what" }; Thread.sleep(10) }
    }

    @Test
    fun capsFirstThenMediaAndPong() {
        val s = newServer()
        val pc = connect(s.localPort)!!
        val caps = pc.next()
        assertEquals(FrameType.CONTROL, caps.type)
        assertEquals("""{"t":"caps"}""", String(caps.body))
        waitFor("connected") { s.connected }
        s.sendVideo(byteArrayOf(1, 2, 3), 1000, FrameFlags.KEYFRAME)
        val v = pc.next()
        assertEquals(FrameType.VIDEO, v.type)
        assertEquals(1000L, v.ptsUs)
        assertArrayEquals(byteArrayOf(1, 2, 3), v.body)
        pc.send(FrameType.PING, 42)
        val pong = pc.next()
        assertEquals(FrameType.PONG, pong.type)
        assertEquals(42L, pong.ptsUs)
        assertEquals(123456789L, java.nio.ByteBuffer.wrap(pong.body).order(java.nio.ByteOrder.LITTLE_ENDIAN).long)
        pc.sock.close()
        waitFor("disconnected") { !s.connected }
    }

    @Test
    fun wrongKeyAndWrongPcAreRefused() {
        val s = newServer()
        assertEquals(null, connect(s.localPort, key = ByteArray(32) { 9 }))
        assertEquals(null, connect(s.localPort, id = ByteArray(16) { 1 }))
        assertFalse(s.connected)
        assertEquals(0, changes.get())
        assertNotNull(connect(s.localPort)) // a good PC still gets in afterwards
    }

    @Test
    fun newPcReplacesTheOldConnection() {
        val s = newServer()
        val first = connect(s.localPort)!!
        first.next()
        waitFor("first") { liveCount.get() == 1 }
        val second = connect(s.localPort)!!
        second.next()
        // the old socket gets closed by the phone
        val closed = try { while (true) first.next(); false } catch (_: Exception) { true }
        assertTrue(closed)
        assertTrue(s.connected) // the old connection ending must not clear the new one
        Thread.sleep(200)
        assertTrue(s.connected)
        s.sendAudio(byteArrayOf(5), 7)
        assertEquals(FrameType.AUDIO, second.next().type)
    }

    @Test
    fun silentPeerIsDroppedAfterTheIdleTimeout() {
        val s = newServer(idleMs = 300)
        val pc = connect(s.localPort)!!
        pc.next()
        waitFor("connected") { s.connected }
        waitFor("dropped") { !s.connected } // we send no ping
    }

    @Test
    fun onlyThreeHandshakesAtOnceAndEachHasADeadline() {
        val s = StreamServer(
            0, pairKey, phoneId, pcId, helloJson = { "{}" }, onClientChanged = { }, onControl = { }, onError = { },
            clockUs = { 0L }, handshakeTimeoutMs = 600,
        ).also { it.start(); server = it }
        val silent = List(3) { Socket(InetAddress.getLoopbackAddress(), s.localPort).apply { soTimeout = 3000 } }
        Thread.sleep(100)
        assertEquals(null, connect(s.localPort)) // no free slot
        // Trickling a byte now and then does not extend the deadline.
        for (i in 0 until 4) {
            Thread.sleep(200)
            try { silent[0].getOutputStream().write(0) } catch (_: java.io.IOException) { }
        }
        for (x in silent) {
            val ended = try { x.getInputStream().read() < 0 } catch (_: java.net.SocketException) { true }
            assertTrue(ended)
        }
        assertNotNull(connect(s.localPort))
    }

    @Test
    fun sendBufferFollowsTheBitrateWithinLimits() {
        assertEquals(64 * 1024, StreamServer.sendBufferFor(0))
        assertEquals(150_000, StreamServer.sendBufferFor(8_000_000))
        assertEquals(256 * 1024, StreamServer.sendBufferFor(40_000_000))
    }

    @Test
    fun tamperedFrameDropsTheConnection() {
        val s = newServer()
        val pc = connect(s.localPort)!!
        pc.next()
        waitFor("connected") { s.connected }
        val wire = pc.writer.seal(FrameType.PING, 0, 1, ByteArray(0))!!
        wire[wire.size - 1] = (wire[wire.size - 1].toInt() xor 1).toByte()
        pc.sock.getOutputStream().write(wire)
        waitFor("dropped") { !s.connected }
    }
}
