package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameType
import org.json.JSONObject
import java.io.IOException
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.atomic.AtomicLong

/**
 * TCP server (decision D9): the phone listens, the PC connects. One client at a time.
 *
 * M2 only speaks the DEBUG plaintext framing ([PlainFraming]); the encrypted handshake arrives in M5.
 * Frames are numbered by the writer thread, so queue drops never leave gaps in the sequence.
 */
class StreamServer(
    private val port: Int,
    private val helloJson: () -> String,
    private val onClientChanged: (connected: Boolean) -> Unit,
    private val onControl: (JSONObject) -> Unit,
    private val onError: (String) -> Unit,
) {
    private var server: ServerSocket? = null
    private var acceptThread: Thread? = null
    @Volatile private var client: Client? = null
    @Volatile private var stopped = false

    val bytesSent = AtomicLong()
    val connected: Boolean get() = client != null
    val droppedVideo: Long get() = client?.queue?.droppedVideo ?: 0
    val queuedMs: Long get() = client?.queue?.queuedMs() ?: 0

    fun start() {
        val s = ServerSocket()
        s.reuseAddress = true
        s.bind(InetSocketAddress(port))
        server = s
        acceptThread = Thread({ acceptLoop(s) }, "phonecam-accept").also { it.start() }
    }

    private fun acceptLoop(s: ServerSocket) {
        while (!stopped) {
            val sock = try { s.accept() } catch (e: IOException) { if (!stopped) onError("Accept failed: ${e.message}"); return }
            if (client != null) { // one PC at a time
                try { sock.close() } catch (_: IOException) { }
                continue
            }
            Client(sock).also { client = it }.run()
        }
    }

    fun sendVideo(data: ByteArray, ptsUs: Long, flags: Int) { client?.queue?.offer(FrameType.VIDEO, flags, ptsUs, data) }
    fun sendAudio(pcm: ByteArray, ptsUs: Long) { client?.queue?.offer(FrameType.AUDIO, 0, ptsUs, pcm) }

    /** True once after the queue dropped video and wants the encoder to emit a keyframe. */
    fun takeKeyframeRequest(): Boolean = client?.queue?.takeKeyframeRequest() ?: false

    fun stop() {
        stopped = true
        try { server?.close() } catch (_: IOException) { }
        client?.close()
        acceptThread?.join(1000)
    }

    private inner class Client(val sock: Socket) {
        val queue = OutQueue()
        private var seq = 0L

        fun run() {
            try {
                sock.tcpNoDelay = true
                onClientChanged(true)
                // Hello first, then the media; keyframe request is made by the engine on connect.
                queue.offer(FrameType.CONTROL, 0, 0, helloJson().toByteArray(Charsets.UTF_8))
                val reader = Thread({ readLoop() }, "phonecam-read").also { it.start() }
                writeLoop()
                reader.join(500)
            } catch (e: IOException) {
                // client went away; normal
            } finally {
                close()
                client = null
                onClientChanged(false)
            }
        }

        private fun writeLoop() {
            val out = sock.getOutputStream()
            while (true) {
                val item = queue.take() ?: return
                val wire = PlainFraming.encode(item.type, item.flags, seq, item.ptsUs, item.body) ?: continue
                seq++
                out.write(wire)
                bytesSent.addAndGet(wire.size.toLong())
            }
        }

        private fun readLoop() {
            val reader = PlainFrameReader()
            val buf = ByteArray(4096)
            try {
                val input = sock.getInputStream()
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    reader.push(buf, 0, n)
                    while (true) {
                        val f = reader.next() ?: break
                        when (f.type) {
                            FrameType.PING -> {
                                // pts echoes the PC's ping; the body carries the phone clock (same clock as
                                // the video pts) so the PC can estimate the offset.
                                val now = android.os.SystemClock.elapsedRealtimeNanos() / 1000
                                val body = ByteArray(8) { (now shr (8 * it)).toByte() }
                                queue.offer(FrameType.PONG, 0, f.ptsUs, body)
                            }
                            FrameType.CONTROL -> try {
                                val j = JSONObject(String(f.body, Charsets.UTF_8))
                                if (j.optString("t") == "bye") { close(); return }
                                onControl(j)
                            } catch (_: org.json.JSONException) { /* ignore malformed control */ }
                        }
                    }
                    if (reader.failed) break
                }
            } catch (_: IOException) {
            } finally {
                close()
            }
        }

        fun close() {
            queue.close()
            try { sock.close() } catch (_: IOException) { }
        }
    }
}
