package com.phonecam.engine.protocol

object HandshakeSizes {
    const val ID = 16
    const val NONCE = 32
    const val HELLO = 4 + 2 + ID + NONCE // 54
    const val HELLO_ACK = 4 + 2 + ID + NONCE + Crypto.MAC_SIZE // 86
    const val AUTH = Crypto.MAC_SIZE // 32
    const val VERSION = 1
}

enum class HandshakeError { BAD_LENGTH, BAD_MAGIC, BAD_VERSION, BAD_MAC, UNEXPECTED_PEER, WRONG_STATE }

/** Keys for both directions. p2c = phone to PC, c2p = PC to phone. */
class SessionKeys(val p2c: DirectionKeys, val c2p: DirectionKeys) {
    fun send(isPc: Boolean): DirectionKeys = if (isPc) c2p else p2c
    fun recv(isPc: Boolean): DirectionKeys = if (isPc) p2c else c2p
}

/** Result of a handshake step: [error] is null on success; [output] holds bytes to send, if any. */
class HandshakeStep(val error: HandshakeError?, val output: ByteArray? = null)

object Handshake {
    private val MAGIC = byteArrayOf('P'.code.toByte(), 'C'.code.toByte(), 'A'.code.toByte(), 'M'.code.toByte())
    private val LABEL_PHONE = "phone".toByteArray(Charsets.US_ASCII)
    private val LABEL_PC = "pc".toByteArray(Charsets.US_ASCII)
    private val INFO = "phonecam v1".toByteArray(Charsets.US_ASCII)
    private val VERSION_LE = byteArrayOf(HandshakeSizes.VERSION.toByte(), 0)

    /** HKDF(ikm = pairKey, salt = pcNonce || phoneNonce, info = "phonecam v1") split into 32+32+4+4 bytes. */
    fun deriveSessionKeys(pairKey: ByteArray, pcNonce: ByteArray, phoneNonce: ByteArray): SessionKeys {
        val okm = Crypto.hkdfSha256(pairKey, Crypto.concat(pcNonce, phoneNonce), INFO, 72)
        return SessionKeys(
            p2c = DirectionKeys(okm.copyOfRange(0, 32), okm.copyOfRange(64, 68)),
            c2p = DirectionKeys(okm.copyOfRange(32, 64), okm.copyOfRange(68, 72)),
        )
    }

    internal fun phoneMac(k: ByteArray, pcNonce: ByteArray, phoneNonce: ByteArray) =
        Crypto.hmacSha256(k, LABEL_PHONE, pcNonce, phoneNonce)

    internal fun pcMac(k: ByteArray, pcNonce: ByteArray, phoneNonce: ByteArray) =
        Crypto.hmacSha256(k, LABEL_PC, phoneNonce, pcNonce)

    internal fun preamble(): ByteArray = Crypto.concat(MAGIC, VERSION_LE)

    internal fun checkPreamble(msg: ByteArray): HandshakeError? {
        for (i in 0 until 4) if (msg[i] != MAGIC[i]) return HandshakeError.BAD_MAGIC
        val version = (msg[4].toInt() and 0xFF) or ((msg[5].toInt() and 0xFF) shl 8)
        return if (version != HandshakeSizes.VERSION) HandshakeError.BAD_VERSION else null
    }
}

/**
 * PC side (client). Used by tests and tools; the app on the phone uses [PhoneHandshake].
 * Sequence: [hello] -> send; read HELLO_ACK -> [onHelloAck] yields AUTH bytes.
 */
class PcHandshake(
    private val pairKey: ByteArray,
    private val pcId: ByteArray,
    private val pcNonce: ByteArray,
) {
    private enum class State { START, DONE, FAILED }

    private var state = State.START
    var phoneId: ByteArray = ByteArray(0)
        private set
    var keys: SessionKeys? = null
        private set
    val complete: Boolean get() = state == State.DONE

    fun hello(): ByteArray = Crypto.concat(Handshake.preamble(), pcId, pcNonce)

    fun onHelloAck(msg: ByteArray): HandshakeStep {
        if (state != State.START) return HandshakeStep(HandshakeError.WRONG_STATE)
        fun fail(e: HandshakeError): HandshakeStep {
            state = State.FAILED
            return HandshakeStep(e)
        }
        if (msg.size != HandshakeSizes.HELLO_ACK) return fail(HandshakeError.BAD_LENGTH)
        Handshake.checkPreamble(msg)?.let { return fail(it) }
        val phoneId = msg.copyOfRange(6, 6 + HandshakeSizes.ID)
        val phoneNonce = msg.copyOfRange(6 + HandshakeSizes.ID, 6 + HandshakeSizes.ID + HandshakeSizes.NONCE)
        val theirMac = msg.copyOfRange(6 + HandshakeSizes.ID + HandshakeSizes.NONCE, msg.size)
        if (!Crypto.constantTimeEquals(Handshake.phoneMac(pairKey, pcNonce, phoneNonce), theirMac)) {
            return fail(HandshakeError.BAD_MAC)
        }
        this.phoneId = phoneId
        keys = Handshake.deriveSessionKeys(pairKey, pcNonce, phoneNonce)
        state = State.DONE
        return HandshakeStep(null, Handshake.pcMac(pairKey, pcNonce, phoneNonce))
    }
}

/**
 * Phone side (server). Sequence: read [HandshakeSizes.HELLO] bytes -> [onHello] yields HELLO_ACK;
 * read [HandshakeSizes.AUTH] bytes -> [onAuth]; then [keys] is set.
 * [expectedPcId] (when non-null) rejects HELLOs from any other PC.
 */
class PhoneHandshake(
    private val pairKey: ByteArray,
    private val phoneId: ByteArray,
    private val phoneNonce: ByteArray,
    private val expectedPcId: ByteArray? = null,
) {
    private enum class State { START, WAIT_AUTH, DONE, FAILED }

    private var state = State.START
    private var pcNonce = ByteArray(0)
    var pcId: ByteArray = ByteArray(0)
        private set
    var keys: SessionKeys? = null
        private set
    val complete: Boolean get() = state == State.DONE

    private fun fail(e: HandshakeError): HandshakeStep {
        state = State.FAILED
        return HandshakeStep(e)
    }

    fun onHello(msg: ByteArray): HandshakeStep {
        if (state != State.START) return HandshakeStep(HandshakeError.WRONG_STATE)
        if (msg.size != HandshakeSizes.HELLO) return fail(HandshakeError.BAD_LENGTH)
        Handshake.checkPreamble(msg)?.let { return fail(it) }
        val id = msg.copyOfRange(6, 6 + HandshakeSizes.ID)
        if (expectedPcId != null && !Crypto.constantTimeEquals(expectedPcId, id)) {
            return fail(HandshakeError.UNEXPECTED_PEER)
        }
        pcId = id
        pcNonce = msg.copyOfRange(6 + HandshakeSizes.ID, msg.size)
        state = State.WAIT_AUTH
        val mac = Handshake.phoneMac(pairKey, pcNonce, phoneNonce)
        return HandshakeStep(null, Crypto.concat(Handshake.preamble(), phoneId, phoneNonce, mac))
    }

    fun onAuth(msg: ByteArray): HandshakeStep {
        if (state != State.WAIT_AUTH) return HandshakeStep(HandshakeError.WRONG_STATE)
        if (msg.size != HandshakeSizes.AUTH) return fail(HandshakeError.BAD_LENGTH)
        if (!Crypto.constantTimeEquals(Handshake.pcMac(pairKey, pcNonce, phoneNonce), msg)) {
            return fail(HandshakeError.BAD_MAC)
        }
        keys = Handshake.deriveSessionKeys(pairKey, pcNonce, phoneNonce)
        state = State.DONE
        return HandshakeStep(null)
    }
}
