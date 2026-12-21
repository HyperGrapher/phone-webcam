package com.phonecam.engine

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager

/**
 * Foreground service that owns the stream (F11). It shows a persistent notification with a Stop action and
 * holds a partial wake lock so the CPU keeps encoding with the screen off.
 */
class StreamService : Service() {
    private var engine: StreamEngine? = null
    private var wakeLock: PowerManager.WakeLock? = null
    private var wifiLock: WifiManager.WifiLock? = null
    private val mainHandler = Handler(Looper.getMainLooper())
    private var lastStartId = 0

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        lastStartId = startId
        when (intent?.action) {
            ACTION_STOP -> {
                shutdown()
                return START_NOT_STICKY
            }
            ACTION_START -> startStreaming()
            else -> stopSelf(startId)
        }
        return START_NOT_STICKY // a dead stream is not silently restarted with a stale config
    }

    private fun startStreaming() {
        val config = PhoneCamEngine.pendingConfig
        // The notification must go up within seconds of startForegroundService().
        enterForeground(config?.video != false, config?.mic == true)
        if (config == null || engine != null) return
        acquireLocks()
        lateinit var e: StreamEngine
        e = StreamEngine(applicationContext, PhoneCamEngine.pairing(applicationContext)) { status ->
            // Called on the engine thread. A run that was replaced must not overwrite the new one.
            val active = PhoneCamEngine.activeEngine
            if (active === e || active == null) PhoneCamEngine.publish(status)
            if (status.state == EngineState.ERROR || status.state == EngineState.IDLE) {
                mainHandler.post { if (engine === e) shutdown() }
            }
        }
        engine = e
        PhoneCamEngine.activeEngine = e
        e.statsSink = { PhoneCamEngine.publish(it) }
        e.start(config, PhoneCamEngine.previewSurface)
    }

    private fun enterForeground(video: Boolean, mic: Boolean) {
        val nm = getSystemService(NOTIFICATION_SERVICE) as NotificationManager
        if (Build.VERSION.SDK_INT >= 26) {
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL, "Streaming", NotificationManager.IMPORTANCE_LOW)
                    .apply { description = "Shown while the camera or microphone is live" },
            )
        }
        val notification = buildNotification(video, mic)
        if (Build.VERSION.SDK_INT >= 29) {
            // Declare only what is really in use: a voice-only stream must not claim the camera.
            var type = 0
            if (video) type = type or ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
            if (mic && checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) {
                type = type or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
            }
            if (type != 0) startForeground(NOTIFICATION_ID, notification, type) else startForeground(NOTIFICATION_ID, notification)
        } else {
            startForeground(NOTIFICATION_ID, notification)
        }
    }

    private fun buildNotification(video: Boolean, mic: Boolean): Notification {
        val stop = PendingIntent.getService(
            this, 1, Intent(this, StreamService::class.java).setAction(ACTION_STOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        val open = packageManager.getLaunchIntentForPackage(packageName)?.let {
            PendingIntent.getActivity(this, 2, it, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        }
        val b = if (Build.VERSION.SDK_INT >= 26) Notification.Builder(this, CHANNEL) else @Suppress("DEPRECATION") Notification.Builder(this)
        return b.setSmallIcon(R.drawable.ic_stat_phonecam)
            .setContentTitle("PhoneCam is live")
            .setContentText(if (video && mic) "Camera and microphone are on" else if (video) "Camera is on" else "Microphone is on (voice only)")
            .setOngoing(true)
            .setContentIntent(open)
            .addAction(Notification.Action.Builder(null, "Stop", stop).build())
            .build()
    }

    private fun acquireWakeLock() {
        val pm = getSystemService(Context.POWER_SERVICE) as PowerManager
        wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "phonecam:stream").apply {
            setReferenceCounted(false)
            acquire(12 * 60 * 60 * 1000L) // safety net; released on stop
        }
    }

    /** Keeps the Wi-Fi radio out of power saving, which adds tens of milliseconds of delay. */
    private fun acquireLocks() {
        acquireWakeLock()
        try {
            val wm = applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager
            @Suppress("DEPRECATION")
            val mode = if (Build.VERSION.SDK_INT >= 29) WifiManager.WIFI_MODE_FULL_LOW_LATENCY else WifiManager.WIFI_MODE_FULL_HIGH_PERF
            wifiLock = wm.createWifiLock(mode, "phonecam:stream").apply { setReferenceCounted(false); acquire() }
        } catch (_: Exception) { /* streaming works without it */ }
    }

    private fun shutdown() {
        val e = engine
        engine = null // the IDLE that stop() reports later must not shut down again
        PhoneCamEngine.activeEngine = null
        e?.stop()
        PhoneCamEngine.publish(null as StatsSnapshot?)
        try { wakeLock?.takeIf { it.isHeld }?.release() } catch (_: Exception) { }
        wakeLock = null
        try { wifiLock?.takeIf { it.isHeld }?.release() } catch (_: Exception) { }
        wifiLock = null
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf(lastStartId) // not if a newer start is already on its way
    }

    override fun onDestroy() {
        if (engine != null) shutdown()
        super.onDestroy()
    }

    companion object {
        const val ACTION_START = "com.phonecam.engine.START"
        const val ACTION_STOP = "com.phonecam.engine.STOP"
        private const val CHANNEL = "phonecam_stream"
        private const val NOTIFICATION_ID = 1
    }
}
