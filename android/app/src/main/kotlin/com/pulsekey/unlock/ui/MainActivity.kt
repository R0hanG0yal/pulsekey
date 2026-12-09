package com.pulsekey.unlock.ui

import android.Manifest
import android.app.NotificationManager
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.biometric.BiometricManager
import androidx.biometric.BiometricPrompt
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.ContentPaste
import androidx.compose.material.icons.filled.Fingerprint
import androidx.compose.material.icons.filled.LaptopWindows
import androidx.compose.material.icons.filled.QrCodeScanner
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.outlined.DarkMode
import androidx.compose.material.icons.outlined.LightMode
import androidx.compose.material.icons.rounded.Home
import androidx.compose.material.icons.rounded.QrCodeScanner
import androidx.compose.material.icons.rounded.VerifiedUser
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import com.pulsekey.unlock.crypto.KeystoreVault
import com.pulsekey.unlock.crypto.PulseCrypto
import com.pulsekey.unlock.data.ConnectionUiState
import com.pulsekey.unlock.data.PairedLaptop
import com.pulsekey.unlock.data.PairingStore
import com.pulsekey.unlock.network.PulseKeyConnectionManager
import com.pulsekey.unlock.network.QrPairPayload
import com.pulsekey.unlock.service.KeepAliveReceiver
import com.pulsekey.unlock.service.PulseKeyListenerService
import com.pulsekey.unlock.ui.theme.LocalPulsePalette
import com.pulsekey.unlock.ui.theme.PulseKeyTheme

private enum class PulseTab { HOME, PAIR, SHIELD }

class MainActivity : FragmentActivity() {

    private var statusBanner by mutableStateOf("")
    private var statusIsError by mutableStateOf(false)
    private var pairingInProgress by mutableStateOf(false)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        PairingStore.init(this)
        if (PairingStore.loadLaptop(this) != null) {
            PulseKeyListenerService.ensureRunning(this)
        }

        setContent {
            val state by PairingStore.state.collectAsState()
            val ctx = LocalContext.current

            PulseKeyTheme(darkTheme = state.darkTheme) {
                val c = LocalPulsePalette.current
                val view = LocalView.current
                SideEffect {
                    @Suppress("DEPRECATION")
                    window.statusBarColor = Color.Transparent.toArgb()
                    @Suppress("DEPRECATION")
                    window.navigationBarColor = Color.Transparent.toArgb()
                    WindowCompat.getInsetsController(window, view).apply {
                        isAppearanceLightStatusBars = !c.isDark
                        isAppearanceLightNavigationBars = !c.isDark
                    }
                }

                var activeTab by remember {
                    mutableStateOf(if (state.pairedLaptop != null) PulseTab.HOME else PulseTab.PAIR)
                }
                var pasteInput by remember { mutableStateOf("") }
                var relayInput by remember(state.pairedLaptop?.relayUrl) {
                    mutableStateOf(state.pairedLaptop?.relayUrl ?: "wss://pulsekey-relay.onrender.com")
                }

                val notifPermissionLauncher = rememberLauncherForActivityResult(
                    ActivityResultContracts.RequestPermission()
                ) { }

                val qrLauncher = rememberLauncherForActivityResult(ScanContract()) { result ->
                    val raw = result.contents
                    if (!raw.isNullOrBlank()) {
                        handleScannedPairingUri(raw) {
                            activeTab = PulseTab.HOME
                        }
                    }
                }

                fun launchQrScanner() {
                    val opts = ScanOptions().apply {
                        setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                        setPrompt("Point your camera at the PulseKey QR code on your laptop")
                        setBeepEnabled(false)
                        setOrientationLocked(false)
                    }
                    qrLauncher.launch(opts)
                }

                val cameraPermissionLauncher = rememberLauncherForActivityResult(
                    ActivityResultContracts.RequestPermission()
                ) { granted ->
                    if (granted) launchQrScanner()
                    else {
                        statusIsError = true
                        statusBanner = "Camera permission denied. Paste pairing link manually below."
                    }
                }

                Surface(modifier = Modifier.fillMaxSize(), color = c.bg) {
                    Box(modifier = Modifier.fillMaxSize()) {
                        Column(
                            modifier = Modifier
                                .fillMaxSize()
                                .statusBarsPadding()
                        ) {
                            AppleTopBar(
                                state = state,
                                onToggleTheme = {
                                    PairingStore.setDarkTheme(ctx, !state.darkTheme)
                                },
                                onBadgeClick = {
                                    activeTab = if (state.pairedLaptop == null) PulseTab.PAIR else PulseTab.SHIELD
                                }
                            )

                            Column(
                                modifier = Modifier
                                    .weight(1f)
                                    .verticalScroll(rememberScrollState())
                                    .padding(horizontal = 16.dp)
                                    .padding(top = 8.dp, bottom = 108.dp),
                                verticalArrangement = Arrangement.spacedBy(14.dp)
                            ) {
                                if (statusBanner.isNotBlank()) {
                                    StatusAlertCard(
                                        message = statusBanner,
                                        isError = statusIsError,
                                        onDismiss = { statusBanner = "" }
                                    )
                                }

                                when (activeTab) {
                                    PulseTab.HOME -> HomeTabContent(
                                        state = state,
                                        onSyncClick = {
                                            PulseKeyListenerService.ensureRunning(ctx)
                                            PulseKeyConnectionManager.restartLoops()
                                            statusIsError = false
                                            statusBanner = "Connection synced & listener active."
                                        },
                                        onOpenPairTab = { activeTab = PulseTab.PAIR },
                                        onOpenShieldTab = { activeTab = PulseTab.SHIELD },
                                        onUnpair = {
                                            KeepAliveReceiver.cancel(ctx)
                                            PairingStore.clearLaptop(ctx)
                                            ctx.stopService(Intent(ctx, PulseKeyListenerService::class.java))
                                            statusIsError = false
                                            statusBanner = "Unpaired laptop."
                                            activeTab = PulseTab.PAIR
                                        },
                                        onRequestNotif = {
                                            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                                                notifPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                                            }
                                        },
                                        onOpenFullScreenSettings = {
                                            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                                                runCatching {
                                                    startActivity(Intent(Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT).apply {
                                                        data = Uri.parse("package:${ctx.packageName}")
                                                    })
                                                }
                                            }
                                        },
                                        onDisableBatteryOpt = {
                                            runCatching {
                                                startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS).apply {
                                                    data = Uri.parse("package:${ctx.packageName}")
                                                })
                                            }
                                        }
                                    )

                                    PulseTab.PAIR -> PairTabContent(
                                        pairingInProgress = pairingInProgress,
                                        pasteInput = pasteInput,
                                        onPasteChange = { pasteInput = it },
                                        onScanQr = {
                                            if (ContextCompat.checkSelfPermission(ctx, Manifest.permission.CAMERA) ==
                                                PackageManager.PERMISSION_GRANTED
                                            ) {
                                                launchQrScanner()
                                            } else {
                                                cameraPermissionLauncher.launch(Manifest.permission.CAMERA)
                                            }
                                        },
                                        onPasteClipboard = {
                                            val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                            val clip = cm.primaryClip?.getItemAt(0)?.coerceToText(ctx)?.toString().orEmpty()
                                            if (clip.isNotBlank()) pasteInput = clip
                                        },
                                        onConnectManual = {
                                            handleScannedPairingUri(pasteInput) {
                                                pasteInput = ""
                                                activeTab = PulseTab.HOME
                                            }
                                        }
                                    )

                                    PulseTab.SHIELD -> ShieldTabContent(
                                        state = state,
                                        relayInput = relayInput,
                                        onRelayChange = { relayInput = it },
                                        onSaveRelay = {
                                            PairingStore.updateRelayUrl(ctx, relayInput)
                                            PulseKeyConnectionManager.restartLoops()
                                            KeepAliveReceiver.scheduleNext(ctx)
                                            statusIsError = false
                                            statusBanner = "Relay URL saved & 13-min keep-alive active."
                                        },
                                        onRequestNotif = {
                                            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                                                notifPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                                            }
                                        },
                                        onOpenFullScreenSettings = {
                                            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                                                runCatching {
                                                    startActivity(Intent(Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT).apply {
                                                        data = Uri.parse("package:${ctx.packageName}")
                                                    })
                                                }
                                            }
                                        },
                                        onDisableBatteryOpt = {
                                            runCatching {
                                                startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS).apply {
                                                    data = Uri.parse("package:${ctx.packageName}")
                                                })
                                            }
                                        }
                                    )
                                }
                            }
                        }

                        AppleFloatingNavDock(
                            activeTab = activeTab,
                            onSelectTab = { activeTab = it },
                            modifier = Modifier
                                .align(Alignment.BottomCenter)
                                .navigationBarsPadding()
                                .padding(horizontal = 20.dp, vertical = 12.dp)
                        )
                    }
                }
            }
        }
    }

    private fun handleScannedPairingUri(raw: String, onPaired: () -> Unit = {}) {
        val qr = PulseKeyConnectionManager.parseQrUri(raw)
        if (qr == null) {
            statusIsError = true
            statusBanner = "Invalid PulseKey QR code / pairing link."
            return
        }
        enrollBiometricAndPair(qr, onPaired)
    }

    private fun enrollBiometricAndPair(qr: QrPairPayload, onPaired: () -> Unit) {
        if (!KeystoreVault.canUseAnyBiometric(this)) {
            statusIsError = true
            statusBanner = "No fingerprint/biometric enrolled in Android Settings -> Security."
            return
        }

        val strongBio = KeystoreVault.canUseStrongBiometricCrypto(this)
        val kUnlock = PulseCrypto.randomBytes(32)
        val executor = ContextCompat.getMainExecutor(this)
        val prompt = BiometricPrompt(
            this,
            executor,
            object : BiometricPrompt.AuthenticationCallback() {
                override fun onAuthenticationSucceeded(result: BiometricPrompt.AuthenticationResult) {
                    pairingInProgress = true
                    statusIsError = false
                    statusBanner = "Completing encrypted pairing with ${qr.pcName}..."

                    val wrapped = try {
                        if (strongBio) {
                            val cipher = result.cryptoObject?.cipher
                                ?: throw IllegalStateException("Missing CryptoObject")
                            KeystoreVault.wrapWithAuthenticatedCipher(cipher, kUnlock, true)
                        } else {
                            val cipher = KeystoreVault.prepareBiometricEncryptCipher(strongBio = false)
                            KeystoreVault.wrapWithAuthenticatedCipher(cipher, kUnlock, false)
                        }
                    } catch (e: Exception) {
                        kUnlock.fill(0)
                        pairingInProgress = false
                        statusIsError = true
                        statusBanner = "Keystore setup failed: ${e.message}"
                        return
                    }

                    PulseKeyConnectionManager.completePairing(this@MainActivity, qr, wrapped, kUnlock) { res ->
                        runOnUiThread {
                            pairingInProgress = false
                            res.onSuccess { laptop ->
                                PulseKeyListenerService.ensureRunning(this@MainActivity)
                                statusIsError = false
                                statusBanner = "Paired with ${laptop.pcName}! Background listener active."
                                onPaired()
                            }.onFailure { err ->
                                statusIsError = true
                                statusBanner = err.message ?: "Pairing failed"
                            }
                        }
                    }
                }

                override fun onAuthenticationError(errorCode: Int, errString: CharSequence) {
                    kUnlock.fill(0)
                    statusIsError = true
                    statusBanner = "Biometric setup cancelled: $errString"
                }
            }
        )

        if (strongBio) {
            val cipher = KeystoreVault.prepareBiometricEncryptCipher(strongBio = true)
            val info = BiometricPrompt.PromptInfo.Builder()
                .setTitle("Bind ${qr.pcName} to Fingerprint")
                .setSubtitle("Hardware-locks your laptop unlock key to Touch ID")
                .setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_STRONG)
                .setNegativeButtonText("Cancel")
                .build()
            prompt.authenticate(info, BiometricPrompt.CryptoObject(cipher))
        } else {
            val info = BiometricPrompt.PromptInfo.Builder()
                .setTitle("Bind ${qr.pcName} to Biometric")
                .setSubtitle("Confirm biometric to complete pairing")
                .setAllowedAuthenticators(
                    BiometricManager.Authenticators.BIOMETRIC_STRONG or
                        BiometricManager.Authenticators.BIOMETRIC_WEAK or
                        BiometricManager.Authenticators.DEVICE_CREDENTIAL
                )
                .build()
            prompt.authenticate(info)
        }
    }
}

@Composable
private fun AppleTopBar(
    state: ConnectionUiState,
    onToggleTheme: () -> Unit,
    onBadgeClick: () -> Unit
) {
    val c = LocalPulsePalette.current
    val badgeText = when {
        state.pairedLaptop == null -> "Unpaired"
        state.lanConnected -> "LAN • Ready"
        state.relayConnected && state.pcOnlineOnRelay -> "Relay • Online"
        state.relayConnected -> "Relay • Ready"
        else -> "Standby"
    }
    val dotColor = when {
        state.pairedLaptop == null -> c.textMuted
        state.lanConnected || (state.relayConnected && state.pcOnlineOnRelay) -> c.green
        state.relayConnected -> c.amber
        else -> c.textMuted
    }

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(34.dp)
                    .clip(CircleShape)
                    .background(c.surface2)
                    .border(1.dp, c.border, CircleShape),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Default.Fingerprint,
                    contentDescription = null,
                    tint = c.textPrimary,
                    modifier = Modifier.size(19.dp)
                )
            }
            Text(
                text = "PulseKey",
                fontSize = 22.sp,
                fontFamily = FontFamily.Serif,
                fontStyle = FontStyle.Italic,
                fontWeight = FontWeight.Bold,
                color = c.textPrimary
            )
        }

        Row(
            modifier = Modifier
                .clip(RoundedCornerShape(99.dp))
                .background(c.surface2)
                .border(1.dp, c.border, RoundedCornerShape(99.dp))
                .clickable { onBadgeClick() }
                .padding(horizontal = 12.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(7.dp)
                    .clip(CircleShape)
                    .background(dotColor)
            )
            Text(
                text = badgeText,
                fontSize = 12.sp,
                fontWeight = FontWeight.Medium,
                color = c.textPrimary
            )
        }

        IconButton(
            onClick = onToggleTheme,
            modifier = Modifier
                .size(36.dp)
                .clip(CircleShape)
                .background(c.surface2)
                .border(1.dp, c.border, CircleShape)
        ) {
            Icon(
                imageVector = if (c.isDark) Icons.Outlined.LightMode else Icons.Outlined.DarkMode,
                contentDescription = "Switch Theme",
                tint = c.textPrimary,
                modifier = Modifier.size(18.dp)
            )
        }
    }
}

@Composable
private fun AppleFloatingNavDock(
    activeTab: PulseTab,
    onSelectTab: (PulseTab) -> Unit,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = RoundedCornerShape(32.dp),
        color = c.surface,
        shadowElevation = if (c.isDark) 18.dp else 12.dp
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .border(1.dp, c.border, RoundedCornerShape(32.dp))
                .padding(horizontal = 8.dp, vertical = 6.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            NavDockItem(
                icon = Icons.Rounded.Home,
                selected = activeTab == PulseTab.HOME,
                onClick = { onSelectTab(PulseTab.HOME) },
                modifier = Modifier.weight(1f)
            )
            NavDockItem(
                icon = Icons.Rounded.QrCodeScanner,
                selected = activeTab == PulseTab.PAIR,
                onClick = { onSelectTab(PulseTab.PAIR) },
                modifier = Modifier.weight(1f)
            )
            NavDockItem(
                icon = Icons.Rounded.VerifiedUser,
                selected = activeTab == PulseTab.SHIELD,
                onClick = { onSelectTab(PulseTab.SHIELD) },
                modifier = Modifier.weight(1f)
            )
        }
    }
}

@Composable
private fun NavDockItem(
    icon: ImageVector,
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    Box(
        modifier = modifier
            .height(44.dp)
            .clip(RoundedCornerShape(24.dp))
            .background(if (selected) c.surface2 else Color.Transparent)
            .clickable { onClick() },
        contentAlignment = Alignment.Center
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = if (selected) c.textPrimary else c.textMuted,
            modifier = Modifier.size(22.dp)
        )
    }
}

@Composable
private fun StatusAlertCard(
    message: String,
    isError: Boolean,
    onDismiss: () -> Unit
) {
    val c = LocalPulsePalette.current
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(c.surface)
            .border(1.dp, if (isError) c.red.copy(alpha = 0.55f) else c.borderStrong, RoundedCornerShape(16.dp))
            .clickable { onDismiss() }
            .padding(horizontal = 14.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(
            text = message,
            color = if (isError) c.red else c.textPrimary,
            fontSize = 13.sp,
            fontWeight = FontWeight.Medium,
            modifier = Modifier.weight(1f)
        )
    }
}

@Composable
private fun HomeTabContent(
    state: ConnectionUiState,
    onSyncClick: () -> Unit,
    onOpenPairTab: () -> Unit,
    onOpenShieldTab: () -> Unit,
    onUnpair: () -> Unit,
    onRequestNotif: () -> Unit,
    onOpenFullScreenSettings: () -> Unit,
    onDisableBatteryOpt: () -> Unit
) {
    val c = LocalPulsePalette.current
    val laptop = state.pairedLaptop

    if (laptop == null) {
        AppleCard {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Box(
                    modifier = Modifier
                        .size(46.dp)
                        .clip(RoundedCornerShape(13.dp))
                        .background(c.surface2)
                        .border(1.dp, c.border, RoundedCornerShape(13.dp)),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(Icons.Default.LaptopWindows, contentDescription = null, tint = c.textPrimary)
                }
                Column {
                    Text("No Laptop Paired", fontSize = 17.sp, fontWeight = FontWeight.Bold, color = c.textPrimary)
                    Text("Link your Windows PC via QR to enable AirPods-style unlock", fontSize = 12.5.sp, color = c.textMuted)
                }
            }
            Spacer(Modifier.height(14.dp))
            Button(
                onClick = onOpenPairTab,
                modifier = Modifier.fillMaxWidth().height(48.dp),
                shape = RoundedCornerShape(99.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.priBtnBg, contentColor = c.priBtnFg)
            ) {
                Icon(Icons.Default.QrCodeScanner, contentDescription = null, modifier = Modifier.size(18.dp))
                Spacer(Modifier.width(8.dp))
                Text("Pair Windows Laptop", fontWeight = FontWeight.SemiBold)
            }
        }
    } else {
        ConnectedLaptopCard(
            laptop = laptop,
            state = state,
            onSyncClick = onSyncClick,
            onOpenShieldTab = onOpenShieldTab,
            onUnpair = onUnpair
        )
    }

    PermissionsCard(
        onlyShowIfIncomplete = true,
        onRequestNotif = onRequestNotif,
        onOpenFullScreenSettings = onOpenFullScreenSettings,
        onDisableBatteryOpt = onDisableBatteryOpt
    )

    AppleCard {
        Text("AirPods-Style Lock Screen Unlock", fontSize = 15.sp, fontWeight = FontWeight.SemiBold, color = c.textPrimary)
        Spacer(Modifier.height(6.dp))
        Text(
            text = "Whenever your Windows laptop wakes or hits the lock screen, PulseKey slides up a proximity sheet directly on this phone showing your laptop name and Touch ID prompt over LAN or Internet.",
            fontSize = 13.sp,
            color = c.textMuted,
            lineHeight = 19.sp
        )
    }
}

@Composable
private fun ConnectedLaptopCard(
    laptop: PairedLaptop,
    state: ConnectionUiState,
    onSyncClick: () -> Unit,
    onOpenShieldTab: () -> Unit,
    onUnpair: () -> Unit
) {
    val c = LocalPulsePalette.current
    val subtitle = when {
        state.lanConnected -> "Direct Local Wi-Fi • Ready"
        state.relayConnected && state.pcOnlineOnRelay -> "Internet Relay • Laptop Online"
        state.relayConnected -> "Internet Relay • Laptop Standby"
        else -> "Searching LAN & Relay..."
    }

    AppleCard {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier.weight(1f)
            ) {
                Box(
                    modifier = Modifier
                        .size(46.dp)
                        .clip(RoundedCornerShape(13.dp))
                        .background(c.surface2)
                        .border(1.dp, c.border, RoundedCornerShape(13.dp)),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = Icons.Default.LaptopWindows,
                        contentDescription = null,
                        tint = c.textPrimary,
                        modifier = Modifier.size(22.dp)
                    )
                }
                Column {
                    Text(
                        text = laptop.pcName,
                        fontSize = 17.sp,
                        fontWeight = FontWeight.Bold,
                        color = c.textPrimary,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(subtitle, fontSize = 12.5.sp, color = c.textMuted)
                }
            }
            Box(
                modifier = Modifier
                    .clip(RoundedCornerShape(99.dp))
                    .background(c.surface2)
                    .border(1.dp, c.border, RoundedCornerShape(99.dp))
                    .padding(horizontal = 10.dp, vertical = 5.dp)
            ) {
                Text(
                    text = if (state.lanConnected) "LAN" else if (state.relayConnected) "Relay" else "Idle",
                    fontSize = 11.5.sp,
                    fontWeight = FontWeight.SemiBold,
                    color = c.textPrimary
                )
            }
        }

        Spacer(Modifier.height(14.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            MetricMiniTile(
                title = "LAN",
                value = if (state.lanConnected) "Linked" else "Wi-Fi",
                sub = laptop.lanIps.firstOrNull() ?: "Local",
                valueColor = if (state.lanConnected) c.green else c.textPrimary,
                modifier = Modifier.weight(1f)
            )
            MetricMiniTile(
                title = "Relay",
                value = when {
                    laptop.relayUrl.isBlank() -> "Off"
                    state.relayConnected && state.pcOnlineOnRelay -> "Online"
                    state.relayConnected -> "Ready"
                    else -> "Retry"
                },
                sub = "13m Warm",
                valueColor = if (state.relayConnected && state.pcOnlineOnRelay) c.green else c.textPrimary,
                modifier = Modifier.weight(1f)
            )
            MetricMiniTile(
                title = "Key",
                value = if (laptop.usesStrongBioCrypto) "Strong" else "Bio",
                sub = "Keystore",
                valueColor = c.textPrimary,
                modifier = Modifier.weight(1f)
            )
        }

        Spacer(Modifier.height(14.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Button(
                onClick = onSyncClick,
                modifier = Modifier.weight(1.25f).height(44.dp),
                shape = RoundedCornerShape(99.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.priBtnBg, contentColor = c.priBtnFg),
                contentPadding = PaddingValues(horizontal = 12.dp)
            ) {
                Icon(Icons.Default.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                Spacer(Modifier.width(6.dp))
                Text("Reconnect", fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
            }
            Box(
                modifier = Modifier
                    .weight(0.95f)
                    .height(44.dp)
                    .clip(RoundedCornerShape(99.dp))
                    .background(c.surface2)
                    .border(1.dp, c.border, RoundedCornerShape(99.dp))
                    .clickable { onOpenShieldTab() },
                contentAlignment = Alignment.Center
            ) {
                Text("Relay", fontSize = 13.sp, fontWeight = FontWeight.Medium, color = c.textPrimary)
            }
            Box(
                modifier = Modifier
                    .weight(0.95f)
                    .height(44.dp)
                    .clip(RoundedCornerShape(99.dp))
                    .background(c.surface2)
                    .border(1.dp, c.border, RoundedCornerShape(99.dp))
                    .clickable { onUnpair() },
                contentAlignment = Alignment.Center
            ) {
                Text("Unpair", fontSize = 13.sp, fontWeight = FontWeight.Medium, color = c.red)
            }
        }
    }
}

@Composable
private fun MetricMiniTile(
    title: String,
    value: String,
    sub: String,
    valueColor: Color,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    Column(
        modifier = modifier
            .clip(RoundedCornerShape(14.dp))
            .background(c.surface2)
            .border(1.dp, c.border, RoundedCornerShape(14.dp))
            .padding(horizontal = 10.dp, vertical = 10.dp)
    ) {
        Text(title, fontSize = 11.sp, color = c.textMuted)
        Spacer(Modifier.height(3.dp))
        Text(value, fontSize = 15.sp, fontWeight = FontWeight.Bold, color = valueColor, maxLines = 1)
        Spacer(Modifier.height(2.dp))
        Text(sub, fontSize = 10.5.sp, color = c.textMuted, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun PairTabContent(
    pairingInProgress: Boolean,
    pasteInput: String,
    onPasteChange: (String) -> Unit,
    onScanQr: () -> Unit,
    onPasteClipboard: () -> Unit,
    onConnectManual: () -> Unit
) {
    val c = LocalPulsePalette.current

    AppleCard {
        Text("Instant QR Pairing", fontSize = 16.5.sp, fontWeight = FontWeight.Bold, color = c.textPrimary)
        Spacer(Modifier.height(6.dp))
        Text(
            text = "Open PulseKey Desktop -> Link & Pairing, enter your Windows password, and point your camera at the QR code.",
            fontSize = 13.sp,
            color = c.textMuted,
            lineHeight = 18.sp
        )
        Spacer(Modifier.height(14.dp))
        Button(
            onClick = onScanQr,
            enabled = !pairingInProgress,
            modifier = Modifier.fillMaxWidth().height(52.dp),
            shape = RoundedCornerShape(99.dp),
            colors = ButtonDefaults.buttonColors(containerColor = c.priBtnBg, contentColor = c.priBtnFg)
        ) {
            Icon(Icons.Default.QrCodeScanner, contentDescription = null, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(8.dp))
            Text(if (pairingInProgress) "Pairing..." else "Scan QR Code", fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
        }
    }

    AppleCard {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Manual Pairing Link", fontSize = 15.5.sp, fontWeight = FontWeight.Bold, color = c.textPrimary)
            Row(
                modifier = Modifier
                    .clip(RoundedCornerShape(99.dp))
                    .background(c.surface2)
                    .border(1.dp, c.border, RoundedCornerShape(99.dp))
                    .clickable { onPasteClipboard() }
                    .padding(horizontal = 10.dp, vertical = 5.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(5.dp)
            ) {
                Icon(Icons.Default.ContentPaste, contentDescription = null, tint = c.textPrimary, modifier = Modifier.size(14.dp))
                Text("Paste", fontSize = 12.sp, fontWeight = FontWeight.Medium, color = c.textPrimary)
            }
        }
        Spacer(Modifier.height(10.dp))
        OutlinedTextField(
            value = pasteInput,
            onValueChange = onPasteChange,
            placeholder = { Text("pulsekey://pair?d=...", color = c.textMuted) },
            maxLines = 3,
            shape = RoundedCornerShape(14.dp),
            colors = OutlinedTextFieldDefaults.colors(
                focusedContainerColor = c.surface2,
                unfocusedContainerColor = c.surface2,
                focusedBorderColor = c.borderStrong,
                unfocusedBorderColor = c.border,
                focusedTextColor = c.textPrimary,
                unfocusedTextColor = c.textPrimary
            ),
            modifier = Modifier.fillMaxWidth()
        )
        Spacer(Modifier.height(12.dp))
        Button(
            onClick = onConnectManual,
            enabled = !pairingInProgress && pasteInput.isNotBlank(),
            modifier = Modifier.fillMaxWidth().height(48.dp),
            shape = RoundedCornerShape(99.dp),
            colors = ButtonDefaults.buttonColors(
                containerColor = c.priBtnBg,
                contentColor = c.priBtnFg,
                disabledContainerColor = c.surface2,
                disabledContentColor = c.textMuted
            )
        ) {
            Text("Connect & Pair", fontWeight = FontWeight.SemiBold)
        }
    }
}

@Composable
private fun ShieldTabContent(
    state: ConnectionUiState,
    relayInput: String,
    onRelayChange: (String) -> Unit,
    onSaveRelay: () -> Unit,
    onRequestNotif: () -> Unit,
    onOpenFullScreenSettings: () -> Unit,
    onDisableBatteryOpt: () -> Unit
) {
    val c = LocalPulsePalette.current

    PermissionsCard(
        onlyShowIfIncomplete = false,
        onRequestNotif = onRequestNotif,
        onOpenFullScreenSettings = onOpenFullScreenSettings,
        onDisableBatteryOpt = onDisableBatteryOpt
    )

    AppleCard {
        Text("Internet Relay & Keep-Alive", fontSize = 15.5.sp, fontWeight = FontWeight.Bold, color = c.textPrimary)
        Spacer(Modifier.height(6.dp))
        Text(
            text = "Enables AirPods-style fingerprint unlock over 4G/5G anywhere with automated 13-min /health pings.",
            fontSize = 12.5.sp,
            color = c.textMuted
        )
        Spacer(Modifier.height(10.dp))
        OutlinedTextField(
            value = relayInput,
            onValueChange = onRelayChange,
            placeholder = { Text("wss://pulsekey-relay.onrender.com", color = c.textMuted) },
            singleLine = true,
            shape = RoundedCornerShape(14.dp),
            colors = OutlinedTextFieldDefaults.colors(
                focusedContainerColor = c.surface2,
                unfocusedContainerColor = c.surface2,
                focusedBorderColor = c.borderStrong,
                unfocusedBorderColor = c.border,
                focusedTextColor = c.textPrimary,
                unfocusedTextColor = c.textPrimary
            ),
            modifier = Modifier.fillMaxWidth()
        )
        Spacer(Modifier.height(10.dp))
        Button(
            onClick = onSaveRelay,
            enabled = state.pairedLaptop != null,
            modifier = Modifier.fillMaxWidth().height(46.dp),
            shape = RoundedCornerShape(99.dp),
            colors = ButtonDefaults.buttonColors(
                containerColor = c.priBtnBg,
                contentColor = c.priBtnFg,
                disabledContainerColor = c.surface2,
                disabledContentColor = c.textMuted
            )
        ) {
            Text(
                text = if (state.pairedLaptop != null) "Save & Reconnect" else "Pair Laptop First",
                fontWeight = FontWeight.SemiBold
            )
        }
    }

    AppleCard {
        Text("Activity Log", fontSize = 15.5.sp, fontWeight = FontWeight.Bold, color = c.textPrimary)
        Spacer(Modifier.height(8.dp))
        val text = if (state.logs.isEmpty()) "Waiting for activity..." else state.logs.joinToString("\n")
        Text(
            text = text,
            fontSize = 11.5.sp,
            fontFamily = FontFamily.Monospace,
            color = c.textMuted,
            lineHeight = 17.sp
        )
    }
}

@Composable
private fun PermissionsCard(
    onlyShowIfIncomplete: Boolean,
    onRequestNotif: () -> Unit,
    onOpenFullScreenSettings: () -> Unit,
    onDisableBatteryOpt: () -> Unit
) {
    val c = LocalPulsePalette.current
    val ctx = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var resumeTick by remember { mutableIntStateOf(0) }
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                resumeTick++
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }

    val notifOk = remember(resumeTick) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            ContextCompat.checkSelfPermission(ctx, Manifest.permission.POST_NOTIFICATIONS) ==
                PackageManager.PERMISSION_GRANTED
        } else true
    }

    val fullScreenOk = remember(resumeTick) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            val nm = ctx.getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
            nm.canUseFullScreenIntent()
        } else true
    }

    val overlayOk = remember(resumeTick) {
        Settings.canDrawOverlays(ctx)
    }

    val batteryUnrestricted = remember(resumeTick) {
        val pm = ctx.getSystemService(Context.POWER_SERVICE) as PowerManager
        pm.isIgnoringBatteryOptimizations(ctx.packageName)
    }
    var xiaomiDismissed by remember { mutableStateOf(PairingStore.isXiaomiHintDismissed(ctx)) }
    val isXiaomi = !xiaomiDismissed && (Build.MANUFACTURER.equals("Xiaomi", ignoreCase = true) ||
        Build.MANUFACTURER.equals("Redmi", ignoreCase = true) ||
        Build.MANUFACTURER.equals("POCO", ignoreCase = true))

    val allCoreOk = notifOk && fullScreenOk && overlayOk && batteryUnrestricted
    if (onlyShowIfIncomplete && allCoreOk && !isXiaomi) return

    AppleCard {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("AirPods-Style Popup Readiness", fontSize = 15.sp, fontWeight = FontWeight.Bold, color = c.textPrimary)
            if (allCoreOk) {
                Icon(Icons.Default.CheckCircle, contentDescription = null, tint = c.green, modifier = Modifier.size(18.dp))
            }
        }
        Spacer(Modifier.height(6.dp))

        if (!overlayOk || !onlyShowIfIncomplete) {
            PermissionRow(
                label = "Popup sheet over other apps",
                granted = overlayOk,
                actionLabel = "Allow",
                onAction = {
                    runCatching {
                        ctx.startActivity(Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:${ctx.packageName}")))
                    }
                }
            )
        }
        if (!notifOk || !onlyShowIfIncomplete) {
            PermissionRow(
                label = "Notifications fallback",
                granted = notifOk,
                actionLabel = "Allow",
                onAction = onRequestNotif
            )
        }
        if (!fullScreenOk || !onlyShowIfIncomplete) {
            PermissionRow(
                label = "Lock-screen wake intent",
                granted = fullScreenOk,
                actionLabel = "Enable",
                onAction = onOpenFullScreenSettings
            )
        }
        if (!batteryUnrestricted || !onlyShowIfIncomplete) {
            PermissionRow(
                label = "Unrestricted background battery",
                granted = batteryUnrestricted,
                actionLabel = "Allow",
                onAction = onDisableBatteryOpt
            )
        }
        if (isXiaomi) {
            Spacer(Modifier.height(6.dp))
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Xiaomi HyperOS: Enable 'Background pop-ups' & 'Lock screen'", color = c.textPrimary, fontSize = 12.5.sp, fontWeight = FontWeight.Medium)
                    Text("Tap Open -> Other Permissions -> Allow both", color = c.textMuted, fontSize = 11.sp)
                }
                TextButton(onClick = {
                    val miuiIntent = Intent("miui.intent.action.APP_PERM_EDITOR").apply {
                        setClassName("com.miui.securitycenter", "com.miui.permcenter.permissions.PermissionsEditorActivity")
                        putExtra("extra_pkgname", ctx.packageName)
                    }
                    runCatching { ctx.startActivity(miuiIntent) }.onFailure {
                        runCatching {
                            ctx.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS).apply {
                                data = Uri.parse("package:${ctx.packageName}")
                            })
                        }
                    }
                }) { Text("Open", color = c.textPrimary, fontWeight = FontWeight.SemiBold) }
                TextButton(onClick = {
                    PairingStore.setXiaomiHintDismissed(ctx, true)
                    xiaomiDismissed = true
                }) { Text("Done", color = c.textMuted) }
            }
        }
    }
}

@Composable
private fun PermissionRow(
    label: String,
    granted: Boolean,
    actionLabel: String,
    onAction: () -> Unit
) {
    val c = LocalPulsePalette.current
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            color = if (granted) c.textMuted else c.amber,
            fontSize = 13.sp,
            fontWeight = FontWeight.Medium,
            modifier = Modifier.weight(1f)
        )
        if (granted) {
            Text("Allowed", color = c.green, fontSize = 12.5.sp, fontWeight = FontWeight.SemiBold)
        } else {
            Box(
                modifier = Modifier
                    .clip(RoundedCornerShape(99.dp))
                    .background(c.surface2)
                    .border(1.dp, c.border, RoundedCornerShape(99.dp))
                    .clickable { onAction() }
                    .padding(horizontal = 12.dp, vertical = 5.dp)
            ) {
                Text(actionLabel, color = c.textPrimary, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
            }
        }
    }
}

@Composable
private fun AppleCard(content: @Composable () -> Unit) {
    val c = LocalPulsePalette.current
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(20.dp))
            .background(c.surface)
            .border(1.dp, c.border, RoundedCornerShape(20.dp))
            .padding(16.dp)
    ) {
        content()
    }
}
