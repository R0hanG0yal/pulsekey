package com.pulsekey.unlock.service

import android.app.KeyguardManager
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.provider.Settings
import androidx.core.app.NotificationCompat
import com.pulsekey.unlock.data.IncomingChallenge
import com.pulsekey.unlock.data.PairingStore
import com.pulsekey.unlock.network.PulseKeyConnectionManager
import com.pulsekey.unlock.ui.MainActivity
import com.pulsekey.unlock.ui.UnlockActivity

class PulseKeyListenerService : Service() {

    companion object {
        const val CHANNEL_STATUS = "pulsekey_status"
        const val CHANNEL_UNLOCK = "pulsekey_unlock_alert"
        const val NOTIF_STATUS_ID = 1001
        const val NOTIF_UNLOCK_ID = 2002

        const val ACTION_UNLOCK_CANCELLED = "com.pulsekey.unlock.ACTION_UNLOCK_CANCELLED"

        fun ensureRunning(context: Context) {
            val intent = Intent(context, PulseKeyListenerService::class.java)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                context.startForegroundService(intent)
            } else {
                context.startService(intent)
            }
        }

        fun dismissUnlockNotification(context: Context) {
            val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
            nm.cancel(NOTIF_UNLOCK_ID)
        }
    }

    override fun onCreate() {
        super.onCreate()
        createChannels()
        val notif = buildStatusNotification()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            startForeground(
                NOTIF_STATUS_ID,
                notif,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_REMOTE_MESSAGING
            )
        } else {
            startForeground(NOTIF_STATUS_ID, notif)
        }

        PulseKeyConnectionManager.start(
            this,
            onChallenge = { challenge -> triggerUnlockPrompt(challenge) },
            onCancelled = { reqId ->
                dismissUnlockNotification(this)
                sendBroadcast(Intent(ACTION_UNLOCK_CANCELLED).apply {
                    setPackage(packageName)
                    putExtra("requestId", reqId)
                })
            }
        )
        KeepAliveReceiver.scheduleNext(this)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (PairingStore.loadLaptop(this) == null) {
            KeepAliveReceiver.cancel(this)
            stopSelf()
            return START_NOT_STICKY
        }
        KeepAliveReceiver.scheduleNext(this)
        return START_STICKY
    }

    override fun onDestroy() {
        PulseKeyConnectionManager.stop()
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    private fun createChannels() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager

        val statusCh = NotificationChannel(
            CHANNEL_STATUS,
            "PulseKey Background Listener",
            NotificationManager.IMPORTANCE_LOW
        ).apply {
            description = "Keeps LAN and Internet Relay connection ready for laptop unlock prompts."
            setShowBadge(false)
        }

        val unlockCh = NotificationChannel(
            CHANNEL_UNLOCK,
            "Laptop Unlock Requests",
            NotificationManager.IMPORTANCE_HIGH
        ).apply {
            description = "Wakes screen and shows fingerprint prompt when laptop lid opens."
            lockscreenVisibility = Notification.VISIBILITY_PUBLIC
            enableVibration(true)
        }

        nm.createNotificationChannel(statusCh)
        nm.createNotificationChannel(unlockCh)
    }

    private fun buildStatusNotification(): Notification {
        val openIntent = PendingIntent.getActivity(
            this, 0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val laptop = PairingStore.loadLaptop(this)
        val subtitle = if (laptop != null) "Ready for ${laptop.pcName} (LAN + Internet)" else "Not paired"
        return NotificationCompat.Builder(this, CHANNEL_STATUS)
            .setSmallIcon(android.R.drawable.ic_lock_idle_lock)
            .setContentTitle("PulseKey Active")
            .setContentText(subtitle)
            .setOngoing(true)
            .setSilent(true)
            .setContentIntent(openIntent)
            .build()
    }

    @Suppress("DEPRECATION")
    private fun triggerUnlockPrompt(challenge: IncomingChallenge) {
        val pm = getSystemService(Context.POWER_SERVICE) as PowerManager
        val wakeLock = pm.newWakeLock(
            PowerManager.SCREEN_BRIGHT_WAKE_LOCK or PowerManager.ACQUIRE_CAUSES_WAKEUP,
            "PulseKey:WakeUnlock"
        )
        runCatching { wakeLock.acquire(8_000L) }

        vibrateBrief()

        val unlockIntent = Intent(this, UnlockActivity::class.java).apply {
            addFlags(
                Intent.FLAG_ACTIVITY_NEW_TASK or
                    Intent.FLAG_ACTIVITY_SINGLE_TOP or
                    Intent.FLAG_ACTIVITY_CLEAR_TOP or
                    Intent.FLAG_ACTIVITY_REORDER_TO_FRONT
            )
            putExtra("requestId", challenge.requestId)
        }

        val canOverlay = Settings.canDrawOverlays(this)
        val km = getSystemService(Context.KEYGUARD_SERVICE) as KeyguardManager
        val directLaunched = if (canOverlay || !pm.isInteractive || km.isKeyguardLocked) {
            runCatching {
                startActivity(unlockIntent)
                true
            }.getOrDefault(false)
        } else {
            false
        }

        // Only keep/post high-priority full-screen notification if overlay wasn't available to launch directly when awake
        if (!directLaunched || !pm.isInteractive || km.isKeyguardLocked) {
            val fullScreenPi = PendingIntent.getActivity(
                this,
                challenge.requestId.hashCode(),
                unlockIntent,
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )

            val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
            val notif = NotificationCompat.Builder(this, CHANNEL_UNLOCK)
                .setSmallIcon(android.R.drawable.ic_lock_idle_lock)
                .setContentTitle("${challenge.pcName} — Trying to unlock")
                .setContentText("Tap to scan fingerprint (${challenge.viaTransport})")
                .setPriority(NotificationCompat.PRIORITY_MAX)
                .setCategory(NotificationCompat.CATEGORY_CALL)
                .setVisibility(NotificationCompat.VISIBILITY_PUBLIC)
                .setAutoCancel(true)
                .setTimeoutAfter(75_000L)
                .setFullScreenIntent(fullScreenPi, true)
                .setContentIntent(fullScreenPi)
                .build()

            nm.notify(NOTIF_UNLOCK_ID, notif)
        }
    }

    @Suppress("DEPRECATION")
    private fun vibrateBrief() {
        runCatching {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                val vm = getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as VibratorManager
                vm.defaultVibrator.vibrate(
                    VibrationEffect.createOneShot(140, VibrationEffect.DEFAULT_AMPLITUDE)
                )
            } else {
                val v = getSystemService(Context.VIBRATOR_SERVICE) as Vibrator
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    v.vibrate(VibrationEffect.createOneShot(140, VibrationEffect.DEFAULT_AMPLITUDE))
                } else {
                    v.vibrate(140)
                }
            }
        }
    }
}
