package com.pulsekey.unlock.ui

import android.app.KeyguardManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.WindowManager
import androidx.activity.compose.setContent
import androidx.biometric.BiometricManager
import androidx.biometric.BiometricPrompt
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Fingerprint
import androidx.compose.material.icons.filled.LaptopWindows
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import androidx.fragment.app.FragmentActivity
import com.pulsekey.unlock.crypto.KeystoreVault
import com.pulsekey.unlock.data.IncomingChallenge
import com.pulsekey.unlock.data.PairingStore
import com.pulsekey.unlock.network.PulseKeyConnectionManager
import com.pulsekey.unlock.service.PulseKeyListenerService
import com.pulsekey.unlock.ui.theme.BgDark
import com.pulsekey.unlock.ui.theme.CardBorder
import com.pulsekey.unlock.ui.theme.CardDark
import com.pulsekey.unlock.ui.theme.CyanAccent
import com.pulsekey.unlock.ui.theme.GreenOk
import com.pulsekey.unlock.ui.theme.PulseKeyTheme
import com.pulsekey.unlock.ui.theme.RoseErr
import com.pulsekey.unlock.ui.theme.TextMuted
import com.pulsekey.unlock.ui.theme.TextPrimary
import kotlinx.coroutines.delay

class UnlockActivity : FragmentActivity() {

    private var statusMessage by mutableStateOf("Touch fingerprint sensor to unlock laptop")
    private var completed by mutableStateOf(false)
    private var autoPromptAttemptedForId: String? = null
    private var promptInFlight = false
    private val mainHandler = Handler(Looper.getMainLooper())

    private val cancelReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            finishAndRemoveTaskSafe()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O_MR1) {
            setShowWhenLocked(true)
            setTurnScreenOn(true)
        } else {
            @Suppress("DEPRECATION")
            window.addFlags(
                WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED or
                    WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON
            )
        }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        val filter = IntentFilter(PulseKeyListenerService.ACTION_UNLOCK_CANCELLED)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            registerReceiver(cancelReceiver, filter, RECEIVER_NOT_EXPORTED)
        } else {
            @Suppress("DEPRECATION")
            registerReceiver(cancelReceiver, filter)
        }

        setContent {
            PulseKeyTheme {
                val state by PairingStore.state.collectAsState()
                val challenge = state.activeChallenge
                var secondsLeft by rememberCountdown(challenge)

                LaunchedEffect(challenge) {
                    if (challenge == null && !completed) {
                        delay(400)
                        if (PairingStore.state.value.activeChallenge == null && !completed) {
                            finishAndRemoveTaskSafe()
                        }
                    }
                }

                UnlockScreen(
                    challenge = challenge,
                    secondsLeft = secondsLeft,
                    statusMessage = statusMessage,
                    completed = completed,
                    onScanClick = {
                        challenge?.let { triggerFingerprintWithKeyguardCheck(it) }
                    },
                    onDenyClick = {
                        challenge?.let { denyAndClose(it) } ?: finishAndRemoveTaskSafe()
                    }
                )
            }
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus || completed || promptInFlight) return
        val challenge = PairingStore.state.value.activeChallenge ?: return
        if (autoPromptAttemptedForId == challenge.requestId) return

        val km = getSystemService(Context.KEYGUARD_SERVICE) as KeyguardManager
        if (!km.isKeyguardLocked) {
            autoPromptAttemptedForId = challenge.requestId
            mainHandler.postDelayed({
                if (!isFinishing && !isDestroyed && !completed && !promptInFlight) {
                    launchBiometricPrompt(challenge)
                }
            }, 220L)
        }
    }

    override fun onDestroy() {
        mainHandler.removeCallbacksAndMessages(null)
        runCatching { unregisterReceiver(cancelReceiver) }
        super.onDestroy()
    }

    private fun triggerFingerprintWithKeyguardCheck(challenge: IncomingChallenge) {
        if (completed || promptInFlight) return
        val km = getSystemService(Context.KEYGUARD_SERVICE) as KeyguardManager
        if (km.isKeyguardLocked) {
            km.requestDismissKeyguard(
                this,
                object : KeyguardManager.KeyguardDismissCallback() {
                    override fun onDismissSucceeded() {
                        mainHandler.postDelayed({
                            if (!isFinishing && !completed) {
                                launchBiometricPrompt(challenge)
                            }
                        }, 160L)
                    }

                    override fun onDismissCancelled() {
                        statusMessage = "Phone unlock cancelled — tap below to try again"
                    }
                }
            )
        } else {
            launchBiometricPrompt(challenge)
        }
    }

    private fun launchBiometricPrompt(challenge: IncomingChallenge) {
        val laptop = PairingStore.loadLaptop(this) ?: run {
            finishAndRemoveTaskSafe()
            return
        }
        if (promptInFlight || completed) return
        promptInFlight = true

        val executor = ContextCompat.getMainExecutor(this)
        val prompt = BiometricPrompt(
            this,
            executor,
            object : BiometricPrompt.AuthenticationCallback() {
                override fun onAuthenticationSucceeded(result: BiometricPrompt.AuthenticationResult) {
                    promptInFlight = false
                    completed = true
                    statusMessage = "Fingerprint verified! Unlocking ${challenge.pcName}..."
                    PulseKeyListenerService.dismissUnlockNotification(this@UnlockActivity)

                    try {
                        val kUnlock = if (laptop.usesStrongBioCrypto) {
                            val cipher = result.cryptoObject?.cipher
                                ?: throw IllegalStateException("Missing authenticated cipher")
                            KeystoreVault.unwrapWithAuthenticatedCipher(cipher, laptop.wrappedKUnlockCtB64)
                        } else {
                            val cipher = KeystoreVault.prepareBiometricDecryptCipher(
                                laptop.wrappedKUnlockIvB64,
                                strongBio = false
                            )
                            KeystoreVault.unwrapWithAuthenticatedCipher(cipher, laptop.wrappedKUnlockCtB64)
                        }
                        PulseKeyConnectionManager.sendUnlockResponse(
                            this@UnlockActivity,
                            challenge,
                            kUnlock,
                            approve = true
                        )
                        statusMessage = "Unlocked ${challenge.pcName}!"
                        mainHandler.postDelayed({ finishAndRemoveTaskSafe() }, 1300L)
                    } catch (e: Exception) {
                        completed = false
                        statusMessage = "Keystore unlock error (${e.message}). Please re-pair in app."
                    }
                }

                override fun onAuthenticationError(errorCode: Int, errString: CharSequence) {
                    promptInFlight = false
                    statusMessage = "Tap button below to verify fingerprint ($errString)"
                }

                override fun onAuthenticationFailed() {
                    statusMessage = "Fingerprint did not match — try again"
                }
            }
        )

        if (laptop.usesStrongBioCrypto) {
            try {
                val cipher = KeystoreVault.prepareBiometricDecryptCipher(
                    laptop.wrappedKUnlockIvB64,
                    strongBio = true
                )
                val info = BiometricPrompt.PromptInfo.Builder()
                    .setTitle("Unlock ${challenge.pcName}")
                    .setSubtitle("${challenge.reason} • ${challenge.viaTransport}")
                    .setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_STRONG)
                    .setNegativeButtonText("Cancel")
                    .build()
                prompt.authenticate(info, BiometricPrompt.CryptoObject(cipher))
            } catch (e: Exception) {
                promptInFlight = false
                statusMessage = "Biometric key invalidated (new fingerprint enrolled?). Please re-pair."
            }
        } else {
            val info = BiometricPrompt.PromptInfo.Builder()
                .setTitle("Unlock ${challenge.pcName}")
                .setSubtitle("${challenge.reason} • ${challenge.viaTransport}")
                .setAllowedAuthenticators(
                    BiometricManager.Authenticators.BIOMETRIC_STRONG or
                        BiometricManager.Authenticators.BIOMETRIC_WEAK or
                        BiometricManager.Authenticators.DEVICE_CREDENTIAL
                )
                .build()
            prompt.authenticate(info)
        }
    }

    private fun denyAndClose(challenge: IncomingChallenge) {
        completed = true
        PulseKeyListenerService.dismissUnlockNotification(this)
        PulseKeyConnectionManager.sendUnlockResponse(this, challenge, null, approve = false)
        finishAndRemoveTaskSafe()
    }

    private fun finishAndRemoveTaskSafe() {
        runCatching { finishAndRemoveTask() }.onFailure { finish() }
    }
}

@Composable
private fun rememberCountdown(challenge: IncomingChallenge?): androidx.compose.runtime.MutableIntState {
    val state = androidx.compose.runtime.remember(challenge?.requestId) { mutableIntStateOf(60) }
    LaunchedEffect(challenge?.requestId) {
        if (challenge == null) return@LaunchedEffect
        while (true) {
            val elapsed = ((System.currentTimeMillis() - challenge.receivedAtMs) / 1000L).toInt()
            val left = (60 - elapsed).coerceAtLeast(0)
            state.intValue = left
            if (left == 0) break
            delay(1000L)
        }
    }
    return state
}

@Composable
private fun UnlockScreen(
    challenge: IncomingChallenge?,
    secondsLeft: Int,
    statusMessage: String,
    completed: Boolean,
    onScanClick: () -> Unit,
    onDenyClick: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxSize(),
        color = BgDark
    ) {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(
                    Brush.verticalGradient(
                        listOf(Color(0xFF0C2236), BgDark, Color(0xFF060912))
                    )
                )
                .padding(24.dp)
        ) {
            Column(
                modifier = Modifier
                    .fillMaxSize(),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.SpaceBetween
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Spacer(Modifier.height(28.dp))
                    Box(
                        modifier = Modifier
                            .size(56.dp)
                            .clip(CircleShape)
                            .background(CardDark)
                            .border(1.dp, CardBorder, CircleShape),
                        contentAlignment = Alignment.Center
                    ) {
                        Icon(
                            imageVector = Icons.Default.LaptopWindows,
                            contentDescription = null,
                            tint = CyanAccent,
                            modifier = Modifier.size(28.dp)
                        )
                    }
                    Spacer(Modifier.height(14.dp))
                    Text(
                        text = challenge?.pcName ?: "Windows Laptop",
                        fontSize = 24.sp,
                        fontWeight = FontWeight.Bold,
                        color = TextPrimary
                    )
                    Spacer(Modifier.height(6.dp))
                    Text(
                        text = if (challenge != null) {
                            "${challenge.reason} • ${challenge.viaTransport}"
                        } else {
                            "Unlock request closed"
                        },
                        fontSize = 14.sp,
                        color = TextMuted
                    )
                    if (challenge != null && challenge.username.isNotBlank()) {
                        Spacer(Modifier.height(4.dp))
                        Text(
                            text = "Account: ${challenge.username}",
                            fontSize = 13.sp,
                            color = CyanAccent
                        )
                    }
                }

                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(24.dp))
                        .background(CardDark.copy(alpha = 0.9f))
                        .border(1.dp, CardBorder, RoundedCornerShape(24.dp))
                        .padding(24.dp)
                ) {
                    Box(
                        modifier = Modifier
                            .size(96.dp)
                            .clip(CircleShape)
                            .background(
                                if (completed) GreenOk.copy(alpha = 0.16f)
                                else CyanAccent.copy(alpha = 0.14f)
                            )
                            .border(
                                2.dp,
                                if (completed) GreenOk else CyanAccent,
                                CircleShape
                            ),
                        contentAlignment = Alignment.Center
                    ) {
                        Icon(
                            imageVector = Icons.Default.Fingerprint,
                            contentDescription = "Fingerprint",
                            tint = if (completed) GreenOk else CyanAccent,
                            modifier = Modifier.size(54.dp)
                        )
                    }

                    Spacer(Modifier.height(18.dp))
                    Text(
                        text = statusMessage,
                        fontSize = 16.sp,
                        fontWeight = FontWeight.Medium,
                        color = TextPrimary,
                        textAlign = TextAlign.Center
                    )
                    if (!completed && challenge != null) {
                        Spacer(Modifier.height(8.dp))
                        Text(
                            text = "Expires in ${secondsLeft}s",
                            fontSize = 13.sp,
                            color = TextMuted
                        )
                    }
                }

                Column(
                    modifier = Modifier.fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    Button(
                        onClick = onScanClick,
                        enabled = !completed && challenge != null,
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(54.dp),
                        shape = RoundedCornerShape(14.dp),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = CyanAccent,
                            contentColor = Color(0xFF04131B)
                        )
                    ) {
                        Text(
                            text = if (completed) "Approved ✓" else "Unlock with Fingerprint",
                            fontSize = 16.sp,
                            fontWeight = FontWeight.Bold
                        )
                    }
                    OutlinedButton(
                        onClick = onDenyClick,
                        enabled = !completed,
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(50.dp),
                        shape = RoundedCornerShape(14.dp)
                    ) {
                        Text("Deny & Dismiss", color = RoseErr, fontWeight = FontWeight.SemiBold)
                    }
                    Spacer(Modifier.height(8.dp))
                }
            }
        }
    }
}
