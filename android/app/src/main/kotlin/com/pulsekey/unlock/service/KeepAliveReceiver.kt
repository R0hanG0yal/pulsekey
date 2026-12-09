package com.pulsekey.unlock.service

import android.app.AlarmManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.os.PowerManager
import android.os.SystemClock
import com.pulsekey.unlock.data.PairingStore
import com.pulsekey.unlock.network.PulseKeyConnectionManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch

class KeepAliveReceiver : BroadcastReceiver() {

    companion object {
        const val ACTION_KEEP_ALIVE = "com.pulsekey.unlock.ACTION_RENDER_KEEP_ALIVE"
        // 13 minutes safely keeps Render Free Tier warm before its 15-minute idle spin-down
        private const val INTERVAL_MS = 13L * 60L * 1000L

        private fun buildPendingIntent(context: Context): PendingIntent {
            val intent = Intent(context, KeepAliveReceiver::class.java).apply {
                action = ACTION_KEEP_ALIVE
            }
            return PendingIntent.getBroadcast(
                context,
                4041,
                intent,
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )
        }

        fun scheduleNext(context: Context) {
            if (!PairingStore.isKeepAliveEnabled(context)) return
            val laptop = PairingStore.loadLaptop(context) ?: return
            if (laptop.relayUrl.isBlank()) return
            val am = context.getSystemService(Context.ALARM_SERVICE) as AlarmManager
            val triggerAt = SystemClock.elapsedRealtime() + INTERVAL_MS
            am.setAndAllowWhileIdle(
                AlarmManager.ELAPSED_REALTIME_WAKEUP,
                triggerAt,
                buildPendingIntent(context)
            )
        }

        fun cancel(context: Context) {
            val am = context.getSystemService(Context.ALARM_SERVICE) as AlarmManager
            am.cancel(buildPendingIntent(context))
        }
    }

    override fun onReceive(context: Context, intent: Intent?) {
        if (PairingStore.loadLaptop(context) == null) return
        if (!PairingStore.isKeepAliveEnabled(context)) return
        scheduleNext(context)
        runCatching { PulseKeyListenerService.ensureRunning(context) }

        val pending = goAsync()
        val pm = context.getSystemService(Context.POWER_SERVICE) as PowerManager
        val wl = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "PulseKey:KeepAlive")
        runCatching { wl.acquire(12_000L) }

        CoroutineScope(Dispatchers.IO).launch {
            try {
                PulseKeyConnectionManager.pingRelayHealthBlocking(context.applicationContext)
            } finally {
                runCatching { if (wl.isHeld) wl.release() }
                pending.finish()
            }
        }
    }
}
