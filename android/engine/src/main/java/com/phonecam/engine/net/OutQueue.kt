package com.phonecam.engine.net

import com.phonecam.engine.protocol.FrameFlags
import com.phonecam.engine.protocol.FrameType

class Outgoing(val type: Int, val flags: Int, val ptsUs: Long, val body: ByteArray, val enqueuedMs: Long)

/**
 * Bounded send queue with the drop policy from the architecture.
 *
 * Video: when the oldest queued video is older than [videoMaxAgeMs], non-key frames are discarded until
 * the next keyframe (the decoder could not use them), and [onKeyframeNeeded] asks the encoder for one at
 * once, at most every [keyframeRequestIntervalMs]. A keyframe replaces queued video that has gone stale.
 * Audio: the oldest blocks are discarded once they are older than [audioMaxAgeMs].
 * The whole queue holds at most [maxBytes]; beyond that the queued video goes.
 * Control and pong overtake media and are never dropped.
 */
class OutQueue(
    private val videoMaxAgeMs: Long = 150,
    private val audioMaxAgeMs: Long = 500,
    private val maxBytes: Int = 2 * 1024 * 1024,
    private val keyframeRequestIntervalMs: Long = 500,
    private val onKeyframeNeeded: () -> Unit = {},
    private val clockMs: () -> Long = { System.nanoTime() / 1_000_000 },
) {
    private val lock = Object()
    private val items = ArrayDeque<Outgoing>()
    private var bytes = 0
    private var closed = false
    private var waitForKey = false
    private var lastRequestMs: Long? = null
    var droppedVideo = 0L
        private set
    var droppedAudio = 0L
        private set

    fun offer(type: Int, flags: Int, ptsUs: Long, body: ByteArray) {
        val now = clockMs()
        var request = false
        synchronized(lock) {
            if (closed) return
            val item = Outgoing(type, flags, ptsUs, body, now)
            var accept = true
            when (type) {
                FrameType.VIDEO -> {
                    val key = flags and FrameFlags.KEYFRAME != 0
                    if (key) {
                        waitForKey = false
                        if (oldestAge(FrameType.VIDEO, now) > videoMaxAgeMs || bytes + body.size > maxBytes) removeVideo()
                    } else {
                        if (bytes + body.size > maxBytes) {
                            removeVideo()
                            waitForKey = true
                        } else if (oldestAge(FrameType.VIDEO, now) > videoMaxAgeMs) {
                            waitForKey = true
                        }
                        if (waitForKey) {
                            droppedVideo++
                            accept = false
                            val last = lastRequestMs
                            if (last == null || now - last >= keyframeRequestIntervalMs) {
                                lastRequestMs = now
                                request = true
                            }
                        }
                    }
                }
                FrameType.AUDIO -> while (oldestAge(FrameType.AUDIO, now) > audioMaxAgeMs || bytes + body.size > maxBytes) {
                    if (!removeOldestAudio()) break
                }
            }
            if (accept) {
                if (type == FrameType.CONTROL || type == FrameType.PONG) {
                    // Ahead of the media, behind earlier control and pong.
                    var i = 0
                    while (i < items.size && (items[i].type == FrameType.CONTROL || items[i].type == FrameType.PONG)) i++
                    items.add(i, item)
                } else {
                    items.addLast(item)
                }
                bytes += body.size
                lock.notifyAll()
            }
        }
        if (request) onKeyframeNeeded() // outside the lock: it calls into the encoder
    }

    /** Blocks until an item is available; returns null once closed and drained. */
    fun take(): Outgoing? = synchronized(lock) {
        while (items.isEmpty()) {
            if (closed) return null
            lock.wait()
        }
        items.removeFirst().also { bytes -= it.body.size }
    }

    /** Age of the oldest queued media in ms (0 if none). */
    fun queuedMs(): Long = synchronized(lock) {
        items.firstOrNull { it.type == FrameType.VIDEO || it.type == FrameType.AUDIO }?.let { clockMs() - it.enqueuedMs } ?: 0
    }

    fun close() = synchronized(lock) {
        closed = true
        lock.notifyAll()
    }

    private fun removeVideo() {
        val it = items.iterator()
        while (it.hasNext()) {
            val item = it.next()
            if (item.type == FrameType.VIDEO) {
                bytes -= item.body.size
                droppedVideo++
                it.remove()
            }
        }
    }

    private fun removeOldestAudio(): Boolean {
        val i = items.indexOfFirst { it.type == FrameType.AUDIO }
        if (i < 0) return false
        bytes -= items.removeAt(i).body.size
        droppedAudio++
        return true
    }

    private fun oldestAge(type: Int, now: Long): Long {
        val first = items.firstOrNull { it.type == type } ?: return 0
        return now - first.enqueuedMs
    }
}
