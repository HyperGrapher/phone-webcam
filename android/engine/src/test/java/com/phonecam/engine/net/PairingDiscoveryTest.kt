package com.phonecam.engine.net

import com.phonecam.engine.pairing.PairingQr
import com.phonecam.engine.protocol.loadVector
import com.phonecam.engine.protocol.objects
import com.phonecam.engine.protocol.unhex
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress

class PairingDiscoveryTest {
    private val v = loadVector("pairing.json")

    @Test
    fun qrUrisParse() {
        val pc = v.getString("pc_id").unhex()
        val key = v.getString("key").unhex()
        for (c in v.getJSONArray("uris").objects()) {
            val qr = PairingQr.parse(c.getString("uri"))
            assertNotNull(c.getString("uri"), qr)
            assertArrayEquals(pc, qr!!.pcId)
            assertArrayEquals(key, qr.key)
            assertEquals(c.getString("name"), qr.pcName)
            val ips = c.getJSONArray("ips")
            assertEquals((0 until ips.length()).map { ips.getString(it) }, qr.ips)
        }
    }

    @Test
    fun badQrUrisAreRejected() {
        val bad = v.getJSONArray("bad_uris")
        for (i in 0 until bad.length()) assertNull(bad.getString(i), PairingQr.parse(bad.getString(i)))
        assertNull(PairingQr.parse("phonecam://pair?v=1&pc=%%%&k=%%%"))
    }

    @Test
    fun discoveryQueryAndReply() {
        val d = v.getJSONObject("discovery")
        val pc = v.getString("pc_id").unhex()
        val query = d.getString("query").unhex()
        assertArrayEquals(pc, Discovery.parseQuery(query))
        assertNull(Discovery.parseQuery(query.copyOf(query.size - 1)))
        assertNull(Discovery.parseQuery(ByteArray(query.size)))
        val reply = Discovery.buildReply(d.getString("phone_id").unhex(), d.getInt("phone_port"), d.getString("phone_name"))
        assertArrayEquals(d.getString("reply").unhex(), reply)
    }

    @Test
    fun longNameIsCutOnACharacterBoundary() {
        val reply = Discovery.buildReply(ByteArray(16), 1, "é".repeat(40)) // 80 bytes
        val name = reply.copyOfRange(23, reply.size)
        assertEquals(64, name.size)
        assertEquals("é".repeat(32), String(name, Charsets.UTF_8))
        val odd = Discovery.buildReply(ByteArray(16), 1, "a" + "é".repeat(40))
        assertEquals(63, odd.size - 23) // 1 + 31*2: never half a character
    }

    @Test
    fun responderAnswersOnlyThePairedPc() {
        val pc = v.getString("pc_id").unhex()
        val phone = ByteArray(16) { it.toByte() }
        val r = DiscoveryResponder(pc, phone, 47110, "Test", udpPort = 0)
        r.start()
        try {
            DatagramSocket().use { s ->
                s.soTimeout = 1000
                val lo = InetAddress.getLoopbackAddress()
                fun ask(id: ByteArray): ByteArray? {
                    val q = "PCAM?".toByteArray() + id
                    s.send(DatagramPacket(q, q.size, lo, r.boundPort))
                    val buf = ByteArray(128)
                    val p = DatagramPacket(buf, buf.size)
                    return try { s.receive(p); buf.copyOf(p.length) } catch (_: java.net.SocketTimeoutException) { null }
                }
                assertArrayEquals(Discovery.buildReply(phone, 47110, "Test"), ask(pc))
                s.soTimeout = 300
                assertNull(ask(ByteArray(16) { 9 }))
            }
        } finally {
            r.stop()
        }
    }
}
