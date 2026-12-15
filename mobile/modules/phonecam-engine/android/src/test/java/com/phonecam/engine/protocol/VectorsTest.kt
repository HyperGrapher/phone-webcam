package com.phonecam.engine.protocol

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PrimitivesTest {
    private val j = loadVector("primitives.json")

    @Test
    fun hmacSha256() {
        for (v in j.getJSONArray("hmac_sha256").objects()) {
            assertArrayEquals(v.getString("mac").unhex(), Crypto.hmacSha256(v.getString("key").unhex(), v.getString("data").unhex()))
        }
        assertArrayEquals(Crypto.hmacSha256(ByteArray(0), ByteArray(0)), Crypto.hmacSha256(ByteArray(32), ByteArray(0)))
    }

    @Test
    fun hkdfSha256() {
        for (v in j.getJSONArray("hkdf_sha256").objects()) {
            val okm = Crypto.hkdfSha256(v.getString("ikm").unhex(), v.getString("salt").unhex(), v.getString("info").unhex(), v.getInt("length"))
            assertArrayEquals(v.getString("okm").unhex(), okm)
        }
        assertEquals(0, Crypto.hkdfSha256(ByteArray(4), ByteArray(0), ByteArray(0), 255 * 32 + 1).size)
    }

    @Test
    fun aesGcm() {
        for (v in j.getJSONArray("aes_256_gcm").objects()) {
            val key = v.getString("key").unhex()
            val nonce = v.getString("nonce").unhex()
            val aad = v.getString("aad").unhex()
            val pt = v.getString("plaintext").unhex()
            val sealedExpected = v.getString("ciphertext").unhex() + v.getString("tag").unhex()
            assertArrayEquals(sealedExpected, Crypto.aes256GcmSeal(key, nonce, aad, pt))
            assertArrayEquals(pt, Crypto.aes256GcmOpen(key, nonce, aad, sealedExpected))
            val bad = sealedExpected.copyOf().also { it[it.size - 1] = (it[it.size - 1].toInt() xor 1).toByte() }
            assertNull(Crypto.aes256GcmOpen(key, nonce, aad, bad))
            assertNull(Crypto.aes256GcmOpen(key, nonce, aad + byteArrayOf(0), sealedExpected))
        }
    }

    @Test
    fun constantTime() {
        assertTrue(Crypto.constantTimeEquals(byteArrayOf(1, 2), byteArrayOf(1, 2)))
        assertFalse(Crypto.constantTimeEquals(byteArrayOf(1, 2), byteArrayOf(1, 3)))
        assertFalse(Crypto.constantTimeEquals(byteArrayOf(1, 2), byteArrayOf(1)))
    }
}

class HandshakeVectorsTest {
    private val j = loadVector("handshake.json")
    private val key = j.getString("pair_key").unhex()
    private val pcId = j.getString("pc_id").unhex()
    private val phoneId = j.getString("phone_id").unhex()
    private val pcNonce = j.getString("pc_nonce").unhex()
    private val phoneNonce = j.getString("phone_nonce").unhex()
    private fun bad(n: String) = j.getJSONObject("bad").getString(n).unhex()

    private fun checkKeys(k: SessionKeys) {
        val e = j.getJSONObject("keys")
        assertArrayEquals(e.getString("k_p2c").unhex(), k.p2c.key)
        assertArrayEquals(e.getString("k_c2p").unhex(), k.c2p.key)
        assertArrayEquals(e.getString("iv_p2c").unhex(), k.p2c.iv)
        assertArrayEquals(e.getString("iv_c2p").unhex(), k.c2p.iv)
    }

    @Test
    fun pcReproducesTranscript() {
        val pc = PcHandshake(key, pcId, pcNonce)
        assertArrayEquals(j.getString("hello").unhex(), pc.hello())
        val step = pc.onHelloAck(j.getString("hello_ack").unhex())
        assertNull(step.error)
        assertArrayEquals(j.getString("auth").unhex(), step.output)
        assertTrue(pc.complete)
        assertArrayEquals(phoneId, pc.phoneId)
        checkKeys(pc.keys!!)
    }

    @Test
    fun phoneReproducesTranscript() {
        val ph = PhoneHandshake(key, phoneId, phoneNonce, pcId)
        val ack = ph.onHello(j.getString("hello").unhex())
        assertNull(ack.error)
        assertArrayEquals(j.getString("hello_ack").unhex(), ack.output)
        assertFalse(ph.complete)
        assertNull(ph.onAuth(j.getString("auth").unhex()).error)
        assertTrue(ph.complete)
        assertArrayEquals(pcId, ph.pcId)
        checkKeys(ph.keys!!)
    }

    @Test
    fun phoneRejectsBadHello() {
        fun run(msg: ByteArray, expect: ByteArray? = null) = PhoneHandshake(key, phoneId, phoneNonce, expect).onHello(msg).error
        assertEquals(HandshakeError.BAD_MAGIC, run(bad("hello_bad_magic")))
        assertEquals(HandshakeError.BAD_VERSION, run(bad("hello_bad_version")))
        assertEquals(HandshakeError.BAD_LENGTH, run(bad("hello_truncated")))
        assertEquals(HandshakeError.BAD_LENGTH, run(ByteArray(0)))
        val other = pcId.copyOf().also { it[0] = (it[0].toInt() xor 1).toByte() }
        assertEquals(HandshakeError.UNEXPECTED_PEER, run(j.getString("hello").unhex(), other))
    }

    @Test
    fun phoneRejectsBadAuthAndOrder() {
        fun started() = PhoneHandshake(key, phoneId, phoneNonce).also { assertNull(it.onHello(j.getString("hello").unhex()).error) }
        val ph = started()
        assertEquals(HandshakeError.BAD_MAC, ph.onAuth(bad("auth_bad_mac")).error)
        assertFalse(ph.complete)
        assertEquals(HandshakeError.WRONG_STATE, ph.onAuth(j.getString("auth").unhex()).error)
        assertEquals(HandshakeError.BAD_LENGTH, started().onAuth(bad("auth_truncated")).error)
        assertEquals(
            HandshakeError.WRONG_STATE,
            PhoneHandshake(key, phoneId, phoneNonce).onAuth(j.getString("auth").unhex()).error,
        )
        assertEquals(HandshakeError.WRONG_STATE, started().onHello(j.getString("hello").unhex()).error)
    }

    @Test
    fun pcRejectsBadAck() {
        fun run(msg: ByteArray) = PcHandshake(key, pcId, pcNonce).let { it.onHelloAck(msg).error.also { _ -> assertFalse(it.complete) } }
        assertEquals(HandshakeError.BAD_MAC, run(bad("ack_bad_mac")))
        assertEquals(HandshakeError.BAD_MAGIC, run(bad("ack_bad_magic")))
        assertEquals(HandshakeError.BAD_VERSION, run(bad("ack_bad_version")))
        assertEquals(HandshakeError.BAD_LENGTH, run(bad("ack_truncated")))
    }

    @Test
    fun wrongPairingKeyIsRejected() {
        val otherKey = key.copyOf().also { it[5] = (it[5].toInt() xor 0x80).toByte() }
        val ack = PhoneHandshake(otherKey, phoneId, phoneNonce).onHello(j.getString("hello").unhex()).output!!
        assertEquals(HandshakeError.BAD_MAC, PcHandshake(key, pcId, pcNonce).onHelloAck(ack).error)
    }

    @Test
    fun endToEndFrames() {
        val pc = PcHandshake(key, pcId, pcNonce)
        val ph = PhoneHandshake(key, phoneId, phoneNonce, pcId)
        val ack = ph.onHello(pc.hello()).output!!
        val auth = pc.onHelloAck(ack).output!!
        assertNull(ph.onAuth(auth).error)
        val w = FrameWriter(ph.keys!!.send(isPc = false))
        val r = FrameReader(pc.keys!!.recv(isPc = true))
        r.push(w.seal(FrameType.VIDEO, FrameFlags.KEYFRAME, 42, byteArrayOf(9, 8, 7))!!)
        val f = r.next()
        assertNotNull(f)
        assertArrayEquals(byteArrayOf(9, 8, 7), f!!.body)
        assertEquals(42L, f.ptsUs)
    }
}

class FrameVectorsTest {
    private val j = loadVector("frames.json")
    private val keys = DirectionKeys(j.getString("key").unhex(), j.getString("iv").unhex())
    private fun bad(n: String) = j.getJSONObject("bad").getString(n).unhex()

    @Test
    fun writerMatchesVectorsByteForByte() {
        val w = FrameWriter(keys)
        for (f in j.getJSONArray("frames").objects()) {
            val wire = w.seal(f.getInt("type"), f.getInt("flags"), f.getLong("pts_us"), f.getString("body").unhex())
            assertArrayEquals(f.getString("wire").unhex(), wire)
        }
    }

    @Test
    fun readerDecodesVectorsWholeAndInChunks() {
        val stream = j.getString("stream").unhex()
        val frames = j.getJSONArray("frames").objects()
        for (chunk in listOf(stream.size, 1, 7)) {
            val r = FrameReader(keys)
            var idx = 0
            var off = 0
            while (off < stream.size) {
                val n = minOf(chunk, stream.size - off)
                r.push(stream, off, n)
                off += n
                while (true) {
                    val f = r.next() ?: break
                    val want = frames[idx++]
                    assertEquals(want.getInt("type"), f.type)
                    assertEquals(want.getInt("flags"), f.flags)
                    assertEquals(want.getLong("seq"), f.seq)
                    assertEquals(want.getLong("pts_us"), f.ptsUs)
                    assertArrayEquals(want.getString("body").unhex(), f.body)
                }
            }
            assertEquals(frames.size, idx)
            assertNull(r.error)
            assertEquals(0, r.buffered)
        }
    }

    private fun firstError(wire: ByteArray): FrameError? {
        val r = FrameReader(keys)
        r.push(wire)
        assertNull(r.next())
        assertNull(r.next()) // sticky
        return r.error
    }

    @Test
    fun readerRejectsMalformedFrames() {
        assertEquals(FrameError.AUTH_FAILED, firstError(bad("tampered_tag")))
        assertEquals(FrameError.AUTH_FAILED, firstError(bad("wrong_key")))
        assertEquals(FrameError.BAD_SEQ, firstError(bad("wrong_seq_first")))
        assertEquals(FrameError.BAD_TYPE, firstError(bad("bad_type_0")))
        assertEquals(FrameError.BAD_TYPE, firstError(bad("bad_type_6")))
        assertEquals(FrameError.BAD_RESERVED, firstError(bad("reserved_nonzero")))
        assertEquals(FrameError.TOO_LARGE, firstError(bad("too_large_length")))
        assertEquals(FrameError.TOO_SMALL, firstError(bad("length_too_small")))
        assertEquals(FrameError.TOO_SMALL, firstError(bad("length_zero")))
    }

    @Test
    fun oversizedLengthRejectedFromFourBytes() {
        val r = FrameReader(keys)
        r.push(bad("too_large_length"), 0, 4)
        assertNull(r.next())
        assertEquals(FrameError.TOO_LARGE, r.error)
    }

    @Test
    fun maxLegalLengthWaitsForData() {
        val r = FrameReader(keys)
        r.push(bad("length_max_ok_prefix"))
        assertNull(r.next())
        assertNull(r.error)
    }

    @Test
    fun replayIsRejected() {
        val r = FrameReader(keys)
        val f0 = j.getJSONArray("frames").getJSONObject(0).getString("wire").unhex()
        r.push(f0)
        assertNotNull(r.next())
        r.push(f0)
        assertNull(r.next())
        assertEquals(FrameError.BAD_SEQ, r.error)
    }

    @Test
    fun writerEnforcesSizeLimit() {
        val w = FrameWriter(keys)
        assertNull(w.seal(FrameType.VIDEO, 0, 0, ByteArray(FrameLimits.MAX_LENGTH)))
        assertEquals(0L, w.nextSeq)
        val largest = ByteArray(FrameLimits.MAX_LENGTH - FrameLimits.HEADER_SIZE - FrameLimits.PTS_SIZE - Crypto.GCM_TAG_SIZE) { 0x5A }
        val wire = w.seal(FrameType.VIDEO, 0, 7, largest)!!
        assertEquals(1L, w.nextSeq)
        val r = FrameReader(keys)
        r.push(wire)
        assertEquals(largest.size, r.next()!!.body.size)
    }

    @Test
    fun emptyBodyRoundTrips() {
        val w = FrameWriter(keys)
        val r = FrameReader(keys)
        for (i in 0 until 3) {
            r.push(w.seal(FrameType.PING, 0, -i.toLong(), ByteArray(0))!!)
            val f = r.next()!!
            assertEquals(0, f.body.size)
            assertEquals(-i.toLong(), f.ptsUs)
        }
    }
}
