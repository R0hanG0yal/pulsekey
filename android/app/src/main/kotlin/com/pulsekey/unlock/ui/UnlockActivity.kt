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
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Fingerprint
import androidx.compose.material.icons.filled.LaptopWindows
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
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

    private val userPresentReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            tryAutoPromptBiometric(delayMs = 200L)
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

        val cancelFilter = IntentFilter(PulseKeyListenerService.ACTION_UNLOCK_CANCELLED)
        val userPresentFilter = IntentFilter(Intent.ACTION_USER_PRESENT)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            registerReceiver(cancelReceiver, cancelFilter, RECEIVER_NOT_EXPORTED)
            registerReceiver(userPresentReceiver, userPresentFilter, RECEIVER_EXPORTED)
        } else {
            @Suppress("DEPRECATION")
            registerReceiver(cancelReceiver, cancelFilter)
            @Suppress("DEPRECATION")
            registerReceiver(userPresentReceiver, userPresentFilter)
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

    override fun onResume() {
        super.onResume()
        PulseKeyListenerService.dismissUnlockNotification(this)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        completed = false
        promptInFlight = false
        autoPromptAttemptedForId = null
        statusMessage = "Touch fingerprint sensor to unlock laptop"
        PulseKeyListenerService.dismissUnlockNotification(this)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            tryAutoPromptBiometric(delayMs = 220L)
        }
    }

    private fun tryAutoPromptBiometric(delayMs: Long) {
        if (completed || promptInFlight) return
        val challenge = PairingStore.state.value.activeChallenge ?: return
        if (autoPromptAttemptedForId == challenge.requestId) return

        val km = getSystemService(Context.KEYGUARD_SERVICE) as KeyguardManager
        if (!km.isKeyguardLocked) {
            autoPromptAttemptedForId = challenge.requestId
            mainHandler.postDelayed({
                if (!isFinishing && !isDestroyed && !completed && !promptInFlight) {
                    launchBiometricPrompt(challenge)
                }
            }, delayMs)
        }
    }

    override fun onDestroy() {
        mainHandler.removeCallbacksAndMessages(null)
        runCatching { unregisterReceiver(cancelReceiver) }
        runCatching { unregisterReceiver(userPresentReceiver) }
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
                    .setTitle(challenge.pcName)
                    .setSubtitle("Trying to unlock • ${challenge.reason} (${challenge.viaTransport})")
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
                .setTitle(challenge.pcName)
                .setSubtitle("Trying to unlock • ${challenge.reason} (${challenge.viaTransport})")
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
    var sheetVisible by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) { sheetVisible = true }

    val pulseTransition = rememberInfiniteTransition(label = "haloPulse")
    val pulseScale by pulseTransition.animateFloat(
        initialValue = 1.0f,
        targetValue = 1.12f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 1200, easing = FastOutSlowInEasing),
            repeatMode = RepeatMode.Reverse
        ),
        label = "pulseScale"
    )

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = 0.25f))
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = { if (!completed) onDenyClick() }
            ),
        contentAlignment = Alignment.BottomCenter
    ) {
        AnimatedVisibility(
            visible = sheetVisible,
            enter = slideInVertically(
                initialOffsetY = { it / 2 },
                animationSpec = tween(durationMillis = 260, easing = FastOutSlowInEasing)
            ) + fadeIn(animationSpec = tween(200)),
            exit = slideOutVertically(
                targetOffsetY = { it / 2 },
                animationSpec = tween(durationMillis = 180)
            ) + fadeOut(animationSpec = tween(150))
        ) {
            Surface(
                modifier = Modifier
                    .fillMaxWidth()
                    .navigationBarsPadding()
                    .padding(horizontal = 12.dp, vertical = 14.dp)
                    .clickable(
                        interactionSource = remember { MutableInteractionSource() },
                        indication = null,
                        onClick = {}
                    ),
                shape = RoundedCornerShape(30.dp),
                color = Color(0xFF121926),
                tonalElevation = 10.dp,
                shadowElevation = 24.dp
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .border(1.dp, Color(0xFF28364D), RoundedCornerShape(30.dp))
                        .padding(horizontal = 22.dp, vertical = 16.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth(),
                        contentAlignment = Alignment.Center
                    ) {
                        Box(
                            modifier = Modifier
                                .width(38.dp)
                                .height(4.dp)
                                .clip(RoundedCornerShape(99.dp))
                                .background(Color(0xFF3A4963))
                        )
                        IconButton(
                            onClick = onDenyClick,
                            enabled = !completed,
                            modifier = Modifier
                                .align(Alignment.CenterEnd)
                                .size(32.dp)
                                .clip(CircleShape)
                                .background(Color(0xFF1E283A))
                        ) {
                            Icon(
                                imageVector = Icons.Default.Close,
                                contentDescription = "Close",
                                tint = TextMuted,
                                modifier = Modifier.size(18.dp)
                            )
                        }
                    }

                    Spacer(Modifier.height(6.dp))
                    Text(
                        text = challenge?.pcName ?: "Windows Laptop",
                        fontSize = 24.sp,
                        fontWeight = FontWeight.Bold,
                        color = TextPrimary,
                        textAlign = TextAlign.Center
                    )
                    Spacer(Modifier.height(4.dp))
                    Text(
                        text = if (completed) "Laptop unlocked!" else "Trying to unlock your laptop",
                        fontSize = 15.sp,
                        fontWeight = FontWeight.SemiBold,
                        color = if (completed) GreenOk else CyanAccent,
                        textAlign = TextAlign.Center
                    )

                    if (challenge != null) {
                        Spacer(Modifier.height(8.dp))
                        Box(
                            modifier = Modifier
                                .clip(RoundedCornerShape(99.dp))
                                .background(Color(0xFF1A2435))
                                .border(1.dp, CardBorder, RoundedCornerShape(99.dp))
                                .padding(horizontal = 12.dp, vertical = 4.dp)
                        ) {
                            val acct = if (challenge.username.isNotBlank()) " • ${challenge.username}" else ""
                            Text(
                                text = "${challenge.reason} • ${challenge.viaTransport}$acct • ${secondsLeft}s",
                                fontSize = 11.5.sp,
                                color = TextMuted
                            )
                        }
                    }

                    Spacer(Modifier.height(22.dp))

                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .size(114.dp)
                            .clickable(enabled = !completed && challenge != null) { onScanClick() }
                    ) {
                        Box(
                            modifier = Modifier
                                .size(104.dp)
                                .scale(if (completed) 1f else pulseScale)
                                .clip(CircleShape)
                                .background(
                                    if (completed) GreenOk.copy(alpha = 0.14f)
                                    else CyanAccent.copy(alpha = 0.12f)
                                )
                        )
                        Box(
                            modifier = Modifier
                                .size(84.dp)
                                .clip(CircleShape)
                                .background(CardDark)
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
                                modifier = Modifier.size(48.dp)
                            )
                        }
                        Box(
                            modifier = Modifier
                                .align(Alignment.BottomEnd)
                                .padding(4.dp)
                                .size(30.dp)
                                .clip(CircleShape)
                                .background(Color(0xFF172234))
                                .border(1.dp, Color(0xFF334461), CircleShape),
                            contentAlignment = Alignment.Center
                        ) {
                            Icon(
                                imageVector = Icons.Default.LaptopWindows,
                                contentDescription = null,
                                tint = if (completed) GreenOk else CyanAccent,
                                modifier = Modifier.size(16.dp)
                            )
                        }
                    }

                    Spacer(Modifier.height(14.dp))
                    Text(
                        text = statusMessage,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.Medium,
                        color = TextPrimary,
                        textAlign = TextAlign.Center
                    )

                    Spacer(Modifier.height(20.dp))
                    Button(
                        onClick = onScanClick,
                        enabled = !completed && challenge != null,
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(52.dp),
                        shape = RoundedCornerShape(16.dp),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (completed) GreenOk else CyanAccent,
                            contentColor = Color(0xFF04131B)
                        )
                    ) {
                        Icon(
                            imageVector = Icons.Default.Fingerprint,
                            contentDescription = null,
                            modifier = Modifier.size(20.dp)
                        )
                        Spacer(Modifier.width(8.dp))
                        Text(
                            text = if (completed) "Unlocked" else "Unlock with Fingerprint",
                            fontSize = 16.sp,
                            fontWeight = FontWeight.Bold
                        )
                    }

                    if (!completed) {
                        Spacer(Modifier.height(4.dp))
                        TextButton(
                            onClick = onDenyClick,
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            Text(
                                text = "Not Now",
                                color = RoseErr,
                                fontSize = 14.sp,
                                fontWeight = FontWeight.SemiBold
                            )
                        }
                    } else {
                        Spacer(Modifier.height(8.dp))
                    }
                }
            }
        }
    }
}
