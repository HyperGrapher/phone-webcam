package com.phonecam.engine.net

import java.io.IOException
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetSocketAddress
import java.net.SocketTimeoutException

/** UDP discovery packets (architecture 3.3, `protocol/spec.md`). */
object Discovery {
    const val PORT = 47111
    private val QUERY_MAGIC = "PCAM?".toByteArray(Charsets.US_ASCII)
    private val REPLY_MAGIC = "PCAM!".toByteArray(Charsets.US_ASCII)
    const val MAX_NAME_BYTES = 64

    /** The pc_id carried by a query, or null if the packet is not a valid query. */
    fun parseQuery(data: ByteArray, length: Int = data.size): ByteArray? {
        if (length != QUERY_MAGIC.size + 16) return null
        for (i in QUERY_MAGIC.indices) if (data[i] != QUERY_MAGIC[i]) return null
        return data.copyOfRange(QUERY_MAGIC.size, length)
    }

    /** `"PCAM!" || phone_id || port (u16 LE) || name (UTF-8, at most 64 bytes, cut on a character boundary)`. */
    fun buildReply(phoneId: ByteArray, port: Int, name: String): ByteArray {
        require(phoneId.size == 16)
        var nameBytes = name.toByteArray(Charsets.UTF_8)
        if (nameBytes.size > MAX_NAME_BYTES) {
            var end = MAX_NAME_BYTES
            while (end > 0 && (nameBytes[end].toInt() and 0xC0) == 0x80) end-- // do not cut a multi-byte character
            nameBytes = nameBytes.copyOf(end)
        }
        return REPLY_MAGIC + phoneId + byteArrayOf(port.toByte(), (port shr 8).toByte()) + nameBytes
    }
}

/**
 * Answers discovery queries from the paired PC while the phone is ready. Unpaired or foreign queries get
 * no answer at all.
 */
class DiscoveryResponder(
    private val pcId: ByteArray,
    private val phoneId: ByteArray,
    private val tcpPort: Int,
    private val name: String,
    private val udpPort: Int = Discovery.PORT,
    private val onError: (String) -> Unit = {},
    /** Replies are spaced at least this far apart (2 a second), however often someone asks. */
    private val minReplyIntervalMs: Long = 500,
) {
    @Volatile private var stopped = false
    private var socket: DatagramSocket? = null
    private var thread: Thread? = null
    val boundPort: Int get() = socket?.localPort ?: -1

    fun start() {
        val s = DatagramSocket(null)
        s.reuseAddress = true
        s.broadcast = true
        s.bind(InetSocketAddress(udpPort))
        s.soTimeout = 500
        socket = s
        thread = Thread({ loop(s) }, "phonecam-discovery").also { it.isDaemon = true; it.start() }
    }

    private fun loop(s: DatagramSocket) {
        val buf = ByteArray(128)
        val reply = Discovery.buildReply(phoneId, tcpPort, name)
        var lastReplyNs: Long? = null
        while (!stopped) {
            val p = DatagramPacket(buf, buf.size)
            try {
                s.receive(p)
            } catch (_: SocketTimeoutException) {
                continue
            } catch (e: IOException) {
                if (!stopped) onError("Discovery stopped: ${e.message}")
                return
            }
            val id = Discovery.parseQuery(buf, p.length) ?: continue
            if (!java.security.MessageDigest.isEqual(id, pcId)) continue
            val now = System.nanoTime()
            if (lastReplyNs?.let { now - it < minReplyIntervalMs * 1_000_000 } == true) continue
            lastReplyNs = now
            try {
                s.send(DatagramPacket(reply, reply.size, p.address, p.port))
            } catch (_: IOException) { }
        }
    }

    fun stop() {
        stopped = true
        try { socket?.close() } catch (_: Exception) { }
        thread?.join(1000)
    }
}
