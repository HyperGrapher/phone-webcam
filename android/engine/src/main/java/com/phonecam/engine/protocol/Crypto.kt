package com.phonecam.engine.protocol

import java.security.GeneralSecurityException
import javax.crypto.Cipher
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/**
 * Primitive crypto for the PhoneCam protocol, built on javax.crypto only (works on API 26).
 * Pure JVM code: no Android classes, so it is unit tested on the host.
 */
object Crypto {
    const val MAC_SIZE = 32
    const val GCM_NONCE_SIZE = 12
    const val GCM_TAG_SIZE = 16

    fun hmacSha256(key: ByteArray, data: ByteArray): ByteArray {
        // SecretKeySpec rejects an empty key; HMAC pads short keys with zeros, so this is equivalent.
        val k = if (key.isEmpty()) ByteArray(MAC_SIZE) else key
        val mac = Mac.getInstance("HmacSHA256")
        mac.init(SecretKeySpec(k, "HmacSHA256"))
        return mac.doFinal(data)
    }

    fun hmacSha256(key: ByteArray, vararg parts: ByteArray): ByteArray = hmacSha256(key, concat(*parts))

    /** RFC 5869 HKDF-SHA256. Returns an empty array if [length] > 255 * 32. */
    fun hkdfSha256(ikm: ByteArray, salt: ByteArray, info: ByteArray, length: Int): ByteArray {
        if (length < 0 || length > 255 * MAC_SIZE) return ByteArray(0)
        val prk = hmacSha256(if (salt.isEmpty()) ByteArray(MAC_SIZE) else salt, ikm)
        val okm = ByteArray(length)
        var t = ByteArray(0)
        var pos = 0
        var counter = 1
        while (pos < length) {
            t = hmacSha256(prk, t, info, byteArrayOf(counter.toByte()))
            val n = minOf(t.size, length - pos)
            System.arraycopy(t, 0, okm, pos, n)
            pos += n
            counter++
        }
        return okm
    }

    /** Returns ciphertext || 16-byte tag. */
    fun aes256GcmSeal(key: ByteArray, nonce: ByteArray, aad: ByteArray, plaintext: ByteArray): ByteArray {
        val c = Cipher.getInstance("AES/GCM/NoPadding")
        c.init(Cipher.ENCRYPT_MODE, SecretKeySpec(key, "AES"), GCMParameterSpec(GCM_TAG_SIZE * 8, nonce))
        c.updateAAD(aad)
        return c.doFinal(plaintext)
    }

    /** Seals many messages with one key: one Cipher, no intermediate arrays. Not thread-safe. */
    class GcmSealer(key: ByteArray) {
        private val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        private val spec = SecretKeySpec(key, "AES")

        /** Writes encrypt([first] || [second]) || tag to [out] at [outOff]. A nonce must never repeat. */
        fun seal(nonce: ByteArray, aad: ByteArray, aadOff: Int, aadLen: Int, first: ByteArray, second: ByteArray, out: ByteArray, outOff: Int) {
            cipher.init(Cipher.ENCRYPT_MODE, spec, GCMParameterSpec(GCM_TAG_SIZE * 8, nonce))
            cipher.updateAAD(aad, aadOff, aadLen)
            var off = outOff
            off += cipher.update(first, 0, first.size, out, off)
            cipher.doFinal(second, 0, second.size, out, off)
        }
    }

    /** [ciphertextAndTag] is ciphertext || tag. Returns null if authentication fails. */
    fun aes256GcmOpen(key: ByteArray, nonce: ByteArray, aad: ByteArray, ciphertextAndTag: ByteArray): ByteArray? {
        return try {
            val c = Cipher.getInstance("AES/GCM/NoPadding")
            c.init(Cipher.DECRYPT_MODE, SecretKeySpec(key, "AES"), GCMParameterSpec(GCM_TAG_SIZE * 8, nonce))
            c.updateAAD(aad)
            c.doFinal(ciphertextAndTag)
        } catch (e: GeneralSecurityException) {
            null // AEADBadTagException and friends
        }
    }

    /** Compares without early exit. Different lengths compare unequal. */
    fun constantTimeEquals(a: ByteArray, b: ByteArray): Boolean {
        if (a.size != b.size) return false
        var diff = 0
        for (i in a.indices) diff = diff or (a[i].toInt() xor b[i].toInt())
        return diff == 0
    }

    fun concat(vararg parts: ByteArray): ByteArray {
        val out = ByteArray(parts.sumOf { it.size })
        var pos = 0
        for (p in parts) {
            System.arraycopy(p, 0, out, pos, p.size)
            pos += p.size
        }
        return out
    }
}
