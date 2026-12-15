package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameFlags
import com.phonecam.engine.protocol.FrameType

class Outgoing(val type: Int, val flags: Int, val ptsUs: Long, val body: ByteArray, val enqueuedMs: Long)

/**
 * Bounded send queue with the drop policy from the architecture: video non-key frames are dropped first
 * when the oldest queued video is older than [videoMaxAgeMs]; audio is dropped only when older than
 * [audioMaxAgeMs]. After a video drop everything up to the next keyframe is discarded too, because the
 * decoder could not use it, and [takeKeyframeRequest] tells the caller to ask the encoder for one.
 * Control, ping and pong are never dropped.
 */
class OutQueue(
    private val videoMaxAgeMs: Long = 150,
    private val audioMaxAgeMs: Long = 500,
    private val clockMs: () -> Long = { System.nanoTime() / 1_000_000 },
) {
    private val lock = Object()
    private val items = ArrayDeque<Outgoing>()
    private var closed = false
    private var waitForKey = false
    private var keyRequested = false
    var droppedVideo = 0L
        private set
    var droppedAudio = 0L
        private set

    fun offer(type: Int, flags: Int, ptsUs: Long, body: ByteArray) {
        val now = clockMs()
        synchronized(lock) {
            if (closed) return
            when (type) {
                FrameType.VIDEO -> {
                    val key = flags and FrameFlags.KEYFRAME != 0
                    if (key) {
                        waitForKey = false
                    } else {
                        if (!waitForKey && oldestAge(FrameType.VIDEO, now) > videoMaxAgeMs) {
                            waitForKey = true
                            keyRequested = true
                        }
                        if (waitForKey) {
                            droppedVideo++
                            return
                        }
                    }
                }
                FrameType.AUDIO -> if (oldestAge(FrameType.AUDIO, now) > audioMaxAgeMs) {
                    droppedAudio++
                    return
                }
            }
            items.addLast(Outgoing(type, flags, ptsUs, body, now))
            lock.notifyAll()
        }
    }

    /** Blocks until an item is available; returns null once closed and drained. */
    fun take(): Outgoing? = synchronized(lock) {
        while (items.isEmpty()) {
            if (closed) return null
            lock.wait()
        }
        items.removeFirst()
    }

    /** True once after a video drop: the caller should request a keyframe from the encoder. */
    fun takeKeyframeRequest(): Boolean = synchronized(lock) {
        val r = keyRequested
        keyRequested = false
        r
    }

    /** Age of the oldest queued item in ms (0 if empty). */
    fun queuedMs(): Long = synchronized(lock) {
        items.firstOrNull()?.let { clockMs() - it.enqueuedMs } ?: 0
    }

    fun close() = synchronized(lock) {
        closed = true
        lock.notifyAll()
    }

    private fun oldestAge(type: Int, now: Long): Long {
        val first = items.firstOrNull { it.type == type } ?: return 0
        return now - first.enqueuedMs
    }
}
