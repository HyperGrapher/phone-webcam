package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameReader
import com.phonecam.engine.protocol.FrameType
import com.phonecam.engine.protocol.FrameWriter
import com.phonecam.engine.protocol.HandshakeSizes
import com.phonecam.engine.protocol.PhoneHandshake
import org.json.JSONObject
import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.security.SecureRandom
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

/**
 * TCP server (decision D9): the phone listens, the PC connects. The handshake authenticates both sides
 * with the pairing key; everything after it is AES-256-GCM framed.
 *
 * Only the paired PC ([expectedPcId]) gets in. A newly authenticated client replaces the current one, so
 * a half-dead old connection can never lock the PC out after Wi-Fi comes back. A client that says nothing
 * for [idleTimeoutMs] is dropped: the PC pings every second.
 *
 * Frames are numbered by each client's writer thread, so queue drops never leave gaps in the sequence.
 */
class StreamServer(
    private val port: Int,
    private val pairKey: ByteArray,
    private val phoneId: ByteArray,
    private val expectedPcId: ByteArray,
    private val helloJson: () -> String,
    private val onClientChanged: (connected: Boolean) -> Unit,
    private val onControl: (JSONObject) -> Unit,
    private val onError: (String) -> Unit,
    private val idleTimeoutMs: Int = 5000,
    /** Phone clock in microseconds, the same clock as the video pts. Injected so JVM tests can run. */
    private val clockUs: () -> Long = { android.os.SystemClock.elapsedRealtimeNanos() / 1000 },
    /** The send queue dropped video: ask the encoder for a keyframe now. */
    private val onKeyframeNeeded: () -> Unit = {},
    /** Kernel send buffer. Kept small so stale video queues where it can be dropped. 0 = system default. */
    private val sendBufferBytes: Int = 0,
    /** A connection has this long, in total, to prove who it is. */
    private val handshakeTimeoutMs: Int = 3000,
) {
    companion object {
        const val MAX_HANDSHAKES = 3

        /** About 150 ms of video at [bitrate] bits/s, between 64 and 256 KB. */
        fun sendBufferFor(bitrate: Int): Int = (bitrate / 8 * 0.15).toInt().coerceIn(64 * 1024, 256 * 1024)
    }

    private val handshaking = AtomicInteger()
    private var server: ServerSocket? = null
    private var acceptThread: Thread? = null
    private val lock = Any()
    @Volatile private var client: Client? = null
    @Volatile private var stopped = false
    private val random = SecureRandom()

    val bytesSent = AtomicLong()
    val connected: Boolean get() = client != null
    val droppedVideo: Long get() = client?.queue?.droppedVideo ?: 0
    val queuedMs: Long get() = client?.queue?.queuedMs() ?: 0
    val localPort: Int get() = server?.localPort ?: -1

    fun start() {
        val s = ServerSocket()
        s.reuseAddress = true
        s.bind(InetSocketAddress(port))
        server = s
        acceptThread = Thread({ acceptLoop(s) }, "phonecam-accept").also { it.isDaemon = true; it.start() }
    }

    private fun acceptLoop(s: ServerSocket) {
        while (!stopped) {
            val sock = try {
                s.accept()
            } catch (e: IOException) {
                if (stopped) return
                if (s.isClosed) {
                    onError("Accept failed: ${e.message}")
                    return
                }
                // For example out of file descriptors for a moment: the stream itself is fine.
                System.err.println("PhoneCam: accept failed, retrying: ${e.message}")
                try { Thread.sleep(100) } catch (_: InterruptedException) { return }
                continue
            }
            if (handshaking.incrementAndGet() > MAX_HANDSHAKES) {
                handshaking.decrementAndGet()
                try { sock.close() } catch (_: IOException) { }
                continue
            }
            // One thread per connection: a stalled handshake must not block a legitimate PC.
            Thread({ Client(sock).run() }, "phonecam-client").also { it.isDaemon = true; it.start() }
        }
    }

    fun sendVideo(data: ByteArray, ptsUs: Long, flags: Int) { client?.queue?.offer(FrameType.VIDEO, flags, ptsUs, data) }
    fun sendAudio(pcm: ByteArray, ptsUs: Long) { client?.queue?.offer(FrameType.AUDIO, 0, ptsUs, pcm) }

    fun stop() {
        stopped = true
        try { server?.close() } catch (_: IOException) { }
        client?.close()
        acceptThread?.join(1000)
    }

    private inner class Client(val sock: Socket) {
        val queue = OutQueue(onKeyframeNeeded = onKeyframeNeeded)

        fun run() {
            var current = false
            var proving = true // counted in `handshaking`
            try {
                sock.tcpNoDelay = true
                if (sendBufferBytes > 0) sock.sendBufferSize = sendBufferBytes
                val input = sock.getInputStream()
                val keys = handshake(input) ?: return
                proving = false
                handshaking.decrementAndGet()
                sock.soTimeout = idleTimeoutMs
                val writer = FrameWriter(keys.send(false))
                val reader = FrameReader(keys.recv(false))

                // Newest authenticated PC wins; the old connection is closed (its own thread cleans up).
                val old: Client?
                synchronized(lock) {
                    if (stopped) return
                    old = client
                    client = this
                    current = true
                }
                old?.close()
                onClientChanged(true)

                // caps first, then media. The keyframe request is made by the engine on connect.
                queue.offer(FrameType.CONTROL, 0, 0, helloJson().toByteArray(Charsets.UTF_8))
                Thread({ writeLoop(writer) }, "phonecam-write").also { it.isDaemon = true; it.start() }
                readLoop(input, reader)
            } catch (_: IOException) {
                // the PC went away or fell silent; normal
            } finally {
                if (proving) handshaking.decrementAndGet()
                close()
                val wasCurrent = synchronized(lock) { (client === this && current).also { if (it) client = null } }
                if (wasCurrent) onClientChanged(false)
            }
        }

        /** Returns the session keys, or null when the peer is not our PC (the socket is then closed by the caller). */
        private fun handshake(input: InputStream): com.phonecam.engine.protocol.SessionKeys? {
            val nonce = ByteArray(HandshakeSizes.NONCE).also { random.nextBytes(it) }
            val hs = PhoneHandshake(pairKey, phoneId, nonce, expectedPcId)
            val deadline = System.nanoTime() + handshakeTimeoutMs * 1_000_000L
            val ack = hs.onHello(readExactly(input, HandshakeSizes.HELLO, deadline))
            if (ack.error != null) return null
            sock.getOutputStream().apply { write(ack.output!!); flush() }
            if (hs.onAuth(readExactly(input, HandshakeSizes.AUTH, deadline)).error != null) return null
            return hs.keys
        }

        private fun writeLoop(writer: FrameWriter) {
            try {
                val out = sock.getOutputStream()
                while (true) {
                    val item = queue.take() ?: return
                    val n = writer.sealIntoBuffer(item.type, item.flags, item.ptsUs, item.body)
                    if (n < 0) continue
                    out.write(writer.buffer, 0, n)
                    bytesSent.addAndGet(n.toLong())
                }
            } catch (_: IOException) {
            } finally {
                close()
            }
        }

        private fun readLoop(input: InputStream, reader: FrameReader) {
            val buf = ByteArray(4096)
            while (true) {
                val n = try {
                    input.read(buf)
                } catch (_: SocketTimeoutException) {
                    return // no ping for idleTimeoutMs: the link is dead
                }
                if (n < 0) return
                reader.push(buf, 0, n)
                while (true) {
                    val f = reader.next() ?: break
                    when (f.type) {
                        FrameType.PING -> {
                            // pts echoes the PC's ping; the body carries the phone clock so the PC can
                            // estimate the offset.
                            val now = clockUs()
                            queue.offer(FrameType.PONG, 0, f.ptsUs, ByteArray(8) { (now shr (8 * it)).toByte() })
                        }
                        FrameType.CONTROL -> try {
                            val j = JSONObject(String(f.body, Charsets.UTF_8))
                            if (j.optString("t") == "bye") return
                            onControl(j)
                        } catch (_: org.json.JSONException) { /* ignore malformed control */ }
                    }
                }
                if (reader.error != null) return // failed authentication or sequence: drop the connection
            }
        }

        fun close() {
            queue.close()
            try { sock.close() } catch (_: IOException) { }
        }
    }

    /** Reads [n] bytes before [deadlineNs], however slowly they trickle in. */
    private fun Client.readExactly(input: InputStream, n: Int, deadlineNs: Long): ByteArray {
        val b = ByteArray(n)
        var off = 0
        while (off < n) {
            val leftMs = (deadlineNs - System.nanoTime()) / 1_000_000
            if (leftMs <= 0) throw SocketTimeoutException("handshake took too long")
            sock.soTimeout = leftMs.toInt()
            val r = input.read(b, off, n - off)
            if (r < 0) throw EOFException()
            off += r
        }
        return b
    }
}
