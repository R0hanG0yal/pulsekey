package com.pulsekey.unlock.service

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import com.pulsekey.unlock.data.PairingStore

class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (PairingStore.loadLaptop(context) != null) {
            PulseKeyListenerService.ensureRunning(context)
            KeepAliveReceiver.scheduleNext(context)
        }
    }
}
