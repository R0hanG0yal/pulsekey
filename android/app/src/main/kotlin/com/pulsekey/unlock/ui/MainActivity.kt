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
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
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
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.ChevronRight
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.ContentPaste
import androidx.compose.material.icons.filled.LaptopWindows
import androidx.compose.material.icons.filled.MoreHoriz
import androidx.compose.material.icons.filled.PhoneAndroid
import androidx.compose.material.icons.outlined.DarkMode
import androidx.compose.material.icons.outlined.LightMode
import androidx.compose.material.icons.outlined.VerifiedUser
import androidx.compose.material.icons.rounded.LaptopWindows
import androidx.compose.material.icons.rounded.VerifiedUser
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.VerticalDivider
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
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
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
import com.pulsekey.unlock.data.PairingStore
import com.pulsekey.unlock.network.PulseKeyConnectionManager
import com.pulsekey.unlock.network.QrPairPayload
import com.pulsekey.unlock.service.KeepAliveReceiver
import com.pulsekey.unlock.service.PulseKeyListenerService
import com.pulsekey.unlock.ui.theme.LocalPulsePalette
import com.pulsekey.unlock.ui.theme.PulseKeyTheme

private enum class MainTab { DEVICES, PROTECTION }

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

                var activeTab by remember { mutableStateOf(MainTab.DEVICES) }
                var showAddLaptop by remember { mutableStateOf(false) }
                var showPasteDialog by remember { mutableStateOf(false) }
                var showPermissionsDialog by remember { mutableStateOf(false) }
                var showRelayDialog by remember { mutableStateOf(false) }
                var showAdvancedDialog by remember { mutableStateOf(false) }
                var showAllLogsDialog by remember { mutableStateOf(false) }

                var pasteInput by remember { mutableStateOf("") }
                var relayInput by remember(state.pairedLaptop?.relayUrl) {
                    mutableStateOf(state.pairedLaptop?.relayUrl ?: "wss://pulsekey-relay.onrender.com")
                }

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
                val overlayOk = remember(resumeTick) { Settings.canDrawOverlays(ctx) }
                val batteryOk = remember(resumeTick) {
                    val pm = ctx.getSystemService(Context.POWER_SERVICE) as PowerManager
                    pm.isIgnoringBatteryOptimizations(ctx.packageName)
                }
                val allCorePermsOk = notifOk && fullScreenOk && overlayOk && batteryOk

                val notifPermissionLauncher = rememberLauncherForActivityResult(
                    ActivityResultContracts.RequestPermission()
                ) { resumeTick++ }

                val qrLauncher = rememberLauncherForActivityResult(ScanContract()) { result ->
                    val raw = result.contents
                    if (!raw.isNullOrBlank()) {
                        handleScannedPairingUri(raw) {
                            showAddLaptop = false
                            activeTab = MainTab.DEVICES
                        }
                    }
                }

                fun launchQrScanner() {
                    val opts = ScanOptions().apply {
                        setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                        setPrompt("Aim camera at the QR code in PulseKey on Windows")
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
                        statusBanner = "Camera permission denied. Use Paste link instead."
                        showPasteDialog = true
                    }
                }

                fun startScanWithPerm() {
                    if (ContextCompat.checkSelfPermission(ctx, Manifest.permission.CAMERA) ==
                        PackageManager.PERMISSION_GRANTED
                    ) {
                        launchQrScanner()
                    } else {
                        cameraPermissionLauncher.launch(Manifest.permission.CAMERA)
                    }
                }

                Surface(modifier = Modifier.fillMaxSize(), color = c.bg) {
                    Box(modifier = Modifier.fillMaxSize()) {
                        if (showAddLaptop) {
                            AddLaptopScreen(
                                pairingInProgress = pairingInProgress,
                                statusBanner = statusBanner,
                                statusIsError = statusIsError,
                                onDismissBanner = { statusBanner = "" },
                                onClose = { showAddLaptop = false },
                                onScanClick = { startScanWithPerm() },
                                onPasteClick = { showPasteDialog = true }
                            )
                        } else {
                            Column(
                                modifier = Modifier
                                    .fillMaxSize()
                                    .statusBarsPadding()
                            ) {
                                when (activeTab) {
                                    MainTab.DEVICES -> DevicesScreen(
                                        state = state,
                                        allPermsOk = allCorePermsOk,
                                        statusBanner = statusBanner,
                                        statusIsError = statusIsError,
                                        onDismissBanner = { statusBanner = "" },
                                        onToggleTheme = { PairingStore.setDarkTheme(ctx, !state.darkTheme) },
                                        onAddLaptop = { showAddLaptop = true },
                                        onReconnect = {
                                            PulseKeyListenerService.ensureRunning(ctx)
                                            PulseKeyConnectionManager.restartLoops()
                                            statusIsError = false
                                            statusBanner = "Connection synced · listener active"
                                        },
                                        onMoreClick = { showAdvancedDialog = true },
                                        onOpenPermissions = { showPermissionsDialog = true },
                                        modifier = Modifier.weight(1f)
                                    )

                                    MainTab.PROTECTION -> ProtectionScreen(
                                        state = state,
                                        allPermsOk = allCorePermsOk,
                                        statusBanner = statusBanner,
                                        statusIsError = statusIsError,
                                        onDismissBanner = { statusBanner = "" },
                                        onToggleTheme = { PairingStore.setDarkTheme(ctx, !state.darkTheme) },
                                        onOpenPermissions = { showPermissionsDialog = true },
                                        onOpenRelay = { showRelayDialog = true },
                                        onToggleKeepAlive = { enabled ->
                                            PairingStore.setKeepAliveEnabled(ctx, enabled)
                                            if (enabled) KeepAliveReceiver.scheduleNext(ctx)
                                            else KeepAliveReceiver.cancel(ctx)
                                        },
                                        onOpenAdvanced = { showAdvancedDialog = true },
                                        onSeeAllLogs = { showAllLogsDialog = true },
                                        modifier = Modifier.weight(1f)
                                    )
                                }
                            }

                            FloatingPillDock(
                                activeTab = activeTab,
                                onSelectTab = { activeTab = it },
                                modifier = Modifier
                                    .align(Alignment.BottomCenter)
                                    .navigationBarsPadding()
                                    .padding(horizontal = 24.dp, vertical = 14.dp)
                            )
                        }

                        if (showPasteDialog) {
                            PasteLinkDialog(
                                pasteInput = pasteInput,
                                pairingInProgress = pairingInProgress,
                                onPasteChange = { pasteInput = it },
                                onPasteFromClipboard = {
                                    val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                    val clip = cm.primaryClip?.getItemAt(0)?.coerceToText(ctx)?.toString().orEmpty()
                                    if (clip.isNotBlank()) pasteInput = clip
                                },
                                onConnect = {
                                    handleScannedPairingUri(pasteInput) {
                                        pasteInput = ""
                                        showPasteDialog = false
                                        showAddLaptop = false
                                        activeTab = MainTab.DEVICES
                                    }
                                },
                                onDismiss = { showPasteDialog = false }
                            )
                        }

                        if (showPermissionsDialog) {
                            PermissionsDialog(
                                notifOk = notifOk,
                                overlayOk = overlayOk,
                                fullScreenOk = fullScreenOk,
                                batteryOk = batteryOk,
                                onRequestNotif = {
                                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                                        notifPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                                    }
                                },
                                onOpenOverlay = {
                                    runCatching {
                                        startActivity(Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:${ctx.packageName}")))
                                    }
                                },
                                onOpenFullScreen = {
                                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                                        runCatching {
                                            startActivity(Intent(Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT).apply {
                                                data = Uri.parse("package:${ctx.packageName}")
                                            })
                                        }
                                    }
                                },
                                onOpenBattery = {
                                    runCatching {
                                        startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS).apply {
                                            data = Uri.parse("package:${ctx.packageName}")
                                        })
                                    }
                                },
                                onDismiss = { showPermissionsDialog = false }
                            )
                        }

                        if (showRelayDialog) {
                            RelayConfigDialog(
                                paired = state.pairedLaptop != null,
                                relayInput = relayInput,
                                onRelayChange = { relayInput = it },
                                onSave = {
                                    PairingStore.updateRelayUrl(ctx, relayInput)
                                    PulseKeyConnectionManager.restartLoops()
                                    if (state.keepAliveEnabled) KeepAliveReceiver.scheduleNext(ctx)
                                    showRelayDialog = false
                                    statusIsError = false
                                    statusBanner = "Internet relay updated"
                                },
                                onDismiss = { showRelayDialog = false }
                            )
                        }

                        if (showAdvancedDialog) {
                            AdvancedDeviceDialog(
                                state = state,
                                onReconnect = {
                                    PulseKeyListenerService.ensureRunning(ctx)
                                    PulseKeyConnectionManager.restartLoops()
                                    showAdvancedDialog = false
                                    statusIsError = false
                                    statusBanner = "Service refreshed"
                                },
                                onOpenRelay = {
                                    showAdvancedDialog = false
                                    showRelayDialog = true
                                },
                                onOpenAddLaptop = {
                                    showAdvancedDialog = false
                                    showAddLaptop = true
                                },
                                onUnpair = {
                                    KeepAliveReceiver.cancel(ctx)
                                    PairingStore.clearLaptop(ctx)
                                    ctx.stopService(Intent(ctx, PulseKeyListenerService::class.java))
                                    showAdvancedDialog = false
                                    statusIsError = false
                                    statusBanner = "Unpaired laptop"
                                },
                                onDismiss = { showAdvancedDialog = false }
                            )
                        }

                        if (showAllLogsDialog) {
                            AllLogsDialog(
                                logs = state.logs,
                                onDismiss = { showAllLogsDialog = false }
                            )
                        }
                    }
                }
            }
        }
    }

    private fun handleScannedPairingUri(raw: String, onPaired: () -> Unit = {}) {
        val qr = PulseKeyConnectionManager.parseQrUri(raw)
        if (qr == null) {
            statusIsError = true
            statusBanner = "Invalid PulseKey QR code or pairing link."
            return
        }
        enrollBiometricAndPair(qr, onPaired)
    }

    private fun enrollBiometricAndPair(qr: QrPairPayload, onPaired: () -> Unit) {
        if (!KeystoreVault.canUseAnyBiometric(this)) {
            statusIsError = true
            statusBanner = "No fingerprint enrolled in Android Settings -> Security."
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
                                if (PairingStore.isKeepAliveEnabled(this@MainActivity)) {
                                    KeepAliveReceiver.scheduleNext(this@MainActivity)
                                }
                                statusIsError = false
                                statusBanner = "Paired with ${laptop.pcName}"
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
                .setTitle("Pair ${qr.pcName}")
                .setSubtitle("Touch fingerprint sensor to bind laptop key")
                .setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_STRONG)
                .setNegativeButtonText("Cancel")
                .build()
            prompt.authenticate(info, BiometricPrompt.CryptoObject(cipher))
        } else {
            val info = BiometricPrompt.PromptInfo.Builder()
                .setTitle("Pair ${qr.pcName}")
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
private fun DevicesScreen(
    state: ConnectionUiState,
    allPermsOk: Boolean,
    statusBanner: String,
    statusIsError: Boolean,
    onDismissBanner: () -> Unit,
    onToggleTheme: () -> Unit,
    onAddLaptop: () -> Unit,
    onReconnect: () -> Unit,
    onMoreClick: () -> Unit,
    onOpenPermissions: () -> Unit,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    val laptop = state.pairedLaptop

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 20.dp)
            .padding(top = 10.dp, bottom = 108.dp),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(
                text = "PulseKey",
                fontSize = 21.sp,
                fontWeight = FontWeight.Bold,
                color = c.textPrimary
            )
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                IconButton(
                    onClick = onToggleTheme,
                    modifier = Modifier
                        .size(38.dp)
                        .clip(CircleShape)
                        .background(c.surface)
                        .border(1.dp, c.border, CircleShape)
                ) {
                    Icon(
                        imageVector = if (c.isDark) Icons.Outlined.LightMode else Icons.Outlined.DarkMode,
                        contentDescription = "Appearance",
                        tint = c.textPrimary,
                        modifier = Modifier.size(18.dp)
                    )
                }
                IconButton(
                    onClick = onAddLaptop,
                    modifier = Modifier
                        .size(38.dp)
                        .clip(CircleShape)
                        .background(c.surface)
                        .border(1.dp, c.border, CircleShape)
                ) {
                    Icon(
                        imageVector = Icons.Default.Add,
                        contentDescription = "Add a laptop",
                        tint = c.textPrimary,
                        modifier = Modifier.size(20.dp)
                    )
                }
            }
        }

        if (statusBanner.isNotBlank()) {
            Spacer(Modifier.height(12.dp))
            CleanBanner(statusBanner, statusIsError, onDismissBanner)
        }

        Spacer(Modifier.height(22.dp))

        // Concentric subtle rings + brushed champagne titanium centerpiece orb (no dots!)
        Box(
            modifier = Modifier
                .size(228.dp)
                .clickable { if (laptop == null) onAddLaptop() else onReconnect() },
            contentAlignment = Alignment.Center
        ) {
            Box(
                modifier = Modifier
                    .size(226.dp)
                    .clip(CircleShape)
                    .border(1.dp, c.border.copy(alpha = 0.55f), CircleShape)
            )
            Box(
                modifier = Modifier
                    .size(170.dp)
                    .clip(CircleShape)
                    .border(1.dp, c.border.copy(alpha = 0.85f), CircleShape)
            )
            Box(
                modifier = Modifier
                    .size(110.dp)
                    .clip(CircleShape)
                    .background(Brush.verticalGradient(listOf(c.champagneTop, c.champagneBottom))),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Default.LaptopWindows,
                    contentDescription = null,
                    tint = c.orbIconTint,
                    modifier = Modifier.size(34.dp)
                )
            }
        }

        Spacer(Modifier.height(18.dp))

        if (laptop != null) {
            Text(
                text = laptop.pcName,
                fontSize = 26.sp,
                lineHeight = 32.sp,
                fontWeight = FontWeight.Bold,
                color = c.textPrimary,
                textAlign = TextAlign.Center,
                maxLines = 2
            )
            Spacer(Modifier.height(6.dp))
            val connText = when {
                state.lanConnected -> "Connected · Direct Wi-Fi"
                state.relayConnected && state.pcOnlineOnRelay -> "Connected · Internet Relay"
                state.relayConnected -> "Standby · Relay Ready"
                else -> "Listening · Wi-Fi & Relay"
            }
            Text(
                text = connText,
                fontSize = 14.5.sp,
                fontWeight = FontWeight.Medium,
                color = c.textMuted,
                textAlign = TextAlign.Center
            )
            Spacer(Modifier.height(10.dp))
            Text(
                text = "Your phone offers fingerprint approval the moment this laptop wakes.",
                fontSize = 13.sp,
                lineHeight = 19.sp,
                color = c.textMuted,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(horizontal = 16.dp)
            )

            Spacer(Modifier.height(22.dp))

            // 3-column joined segmented info strip (exact Page 1 layout)
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .height(IntrinsicSize.Min)
                    .clip(RoundedCornerShape(18.dp))
                    .background(c.surface)
                    .border(1.dp, c.border, RoundedCornerShape(18.dp))
            ) {
                SegmentedMetricCell(
                    label = "Wi-Fi",
                    value = if (state.lanConnected) "Direct" else "Ready",
                    modifier = Modifier.weight(1f)
                )
                VerticalDivider(
                    modifier = Modifier.fillMaxHeight().padding(vertical = 12.dp),
                    thickness = 1.dp,
                    color = c.border
                )
                SegmentedMetricCell(
                    label = "Relay",
                    value = when {
                        laptop.relayUrl.isBlank() -> "Off"
                        state.relayConnected -> "On"
                        else -> "Sync"
                    },
                    modifier = Modifier.weight(1f)
                )
                VerticalDivider(
                    modifier = Modifier.fillMaxHeight().padding(vertical = 12.dp),
                    thickness = 1.dp,
                    color = c.border
                )
                SegmentedMetricCell(
                    label = "Key",
                    value = if (laptop.usesStrongBioCrypto) "Secure" else "Bio",
                    modifier = Modifier.weight(1f)
                )
            }

            Spacer(Modifier.height(20.dp))

            Row(
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Box(
                    modifier = Modifier
                        .height(46.dp)
                        .clip(RoundedCornerShape(99.dp))
                        .background(c.surface)
                        .border(1.dp, c.borderStrong, RoundedCornerShape(99.dp))
                        .clickable { onReconnect() }
                        .padding(horizontal = 28.dp),
                    contentAlignment = Alignment.Center
                ) {
                    Text(
                        text = "Reconnect",
                        fontSize = 14.5.sp,
                        fontWeight = FontWeight.SemiBold,
                        color = c.textPrimary
                    )
                }
                IconButton(
                    onClick = onMoreClick,
                    modifier = Modifier
                        .size(46.dp)
                        .clip(CircleShape)
                        .background(c.surface)
                        .border(1.dp, c.borderStrong, CircleShape)
                ) {
                    Icon(
                        imageVector = Icons.Default.MoreHoriz,
                        contentDescription = "More options",
                        tint = c.textPrimary
                    )
                }
            }
        } else {
            Text(
                text = "No Laptop Paired",
                fontSize = 25.sp,
                lineHeight = 31.sp,
                fontWeight = FontWeight.Bold,
                color = c.textPrimary,
                textAlign = TextAlign.Center
            )
            Spacer(Modifier.height(8.dp))
            Text(
                text = "Pair your Windows PC once so opening the lid pops up fingerprint unlock here over LAN or Internet.",
                fontSize = 13.5.sp,
                lineHeight = 20.sp,
                color = c.textMuted,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(horizontal = 12.dp)
            )
            Spacer(Modifier.height(22.dp))
            Button(
                onClick = onAddLaptop,
                shape = RoundedCornerShape(99.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.priBtnBg, contentColor = c.priBtnFg),
                contentPadding = PaddingValues(horizontal = 28.dp, vertical = 14.dp)
            ) {
                Text("Add a Laptop", fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
            }
        }

        if (!allPermsOk) {
            Spacer(Modifier.height(18.dp))
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(16.dp))
                    .background(c.surface)
                    .border(1.dp, c.border, RoundedCornerShape(16.dp))
                    .clickable { onOpenPermissions() }
                    .padding(horizontal = 16.dp, vertical = 12.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = "Allow popup permission for AirPods sheet",
                    fontSize = 13.sp,
                    color = c.amber,
                    fontWeight = FontWeight.Medium,
                    modifier = Modifier.weight(1f)
                )
                Icon(Icons.Default.ChevronRight, contentDescription = null, tint = c.textMuted)
            }
        }
    }
}

@Composable
private fun SegmentedMetricCell(
    label: String,
    value: String,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    Column(
        modifier = modifier.padding(vertical = 14.dp, horizontal = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Text(
            text = label,
            fontSize = 12.sp,
            color = c.textMuted,
            maxLines = 1,
            softWrap = false
        )
        Spacer(Modifier.height(4.dp))
        Text(
            text = value,
            fontSize = 15.5.sp,
            fontWeight = FontWeight.SemiBold,
            color = c.textPrimary,
            maxLines = 1,
            softWrap = false
        )
    }
}

@Composable
private fun AddLaptopScreen(
    pairingInProgress: Boolean,
    statusBanner: String,
    statusIsError: Boolean,
    onDismissBanner: () -> Unit,
    onClose: () -> Unit,
    onScanClick: () -> Unit,
    onPasteClick: () -> Unit
) {
    val c = LocalPulsePalette.current

    Column(
        modifier = Modifier
            .fillMaxSize()
            .statusBarsPadding()
            .navigationBarsPadding()
            .padding(horizontal = 20.dp, vertical = 14.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.SpaceBetween
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            IconButton(
                onClick = onClose,
                modifier = Modifier
                    .size(40.dp)
                    .clip(CircleShape)
                    .background(c.surface)
                    .border(1.dp, c.border, CircleShape)
            ) {
                Icon(Icons.Default.Close, contentDescription = "Close", tint = c.textPrimary, modifier = Modifier.size(19.dp))
            }
            Text(
                text = "Add a laptop",
                fontSize = 16.5.sp,
                fontWeight = FontWeight.SemiBold,
                color = c.textPrimary
            )
            Spacer(Modifier.size(40.dp))
        }

        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            modifier = Modifier.fillMaxWidth()
        ) {
            if (statusBanner.isNotBlank()) {
                CleanBanner(statusBanner, statusIsError, onDismissBanner)
                Spacer(Modifier.height(16.dp))
            }

            // Champagne bracket QR viewfinder card (tapping scans immediately)
            Box(
                modifier = Modifier
                    .size(254.dp)
                    .clip(RoundedCornerShape(28.dp))
                    .background(c.surface)
                    .border(1.dp, c.border, RoundedCornerShape(28.dp))
                    .clickable(enabled = !pairingInProgress) { onScanClick() },
                contentAlignment = Alignment.Center
            ) {
                val bracketColor = c.champagneTop
                Canvas(modifier = Modifier.fillMaxSize().padding(34.dp)) {
                    val w = size.width
                    val h = size.height
                    val corner = 34.dp.toPx()
                    val r = 12.dp.toPx()
                    val stroke = Stroke(width = 3.2.dp.toPx(), cap = StrokeCap.Round)

                    // Top-left
                    drawPath(
                        Path().apply {
                            moveTo(0f, corner)
                            lineTo(0f, r)
                            quadraticTo(0f, 0f, r, 0f)
                            lineTo(corner, 0f)
                        },
                        color = bracketColor,
                        style = stroke
                    )
                    // Top-right
                    drawPath(
                        Path().apply {
                            moveTo(w - corner, 0f)
                            lineTo(w - r, 0f)
                            quadraticTo(w, 0f, w, r)
                            lineTo(w, corner)
                        },
                        color = bracketColor,
                        style = stroke
                    )
                    // Bottom-left
                    drawPath(
                        Path().apply {
                            moveTo(0f, h - corner)
                            lineTo(0f, h - r)
                            quadraticTo(0f, h, r, h)
                            lineTo(corner, h)
                        },
                        color = bracketColor,
                        style = stroke
                    )
                    // Bottom-right
                    drawPath(
                        Path().apply {
                            moveTo(w - corner, h)
                            lineTo(w - r, h)
                            quadraticTo(w, h, w, h - r)
                            lineTo(w, h - corner)
                        },
                        color = bracketColor,
                        style = stroke
                    )
                    // Center laser beam
                    drawLine(
                        brush = Brush.horizontalGradient(
                            listOf(Color.Transparent, bracketColor.copy(alpha = 0.9f), Color.Transparent)
                        ),
                        start = Offset(6.dp.toPx(), h / 2f),
                        end = Offset(w - 6.dp.toPx(), h / 2f),
                        strokeWidth = 2.dp.toPx(),
                        cap = StrokeCap.Round
                    )
                }
            }

            Spacer(Modifier.height(28.dp))

            Text(
                text = if (pairingInProgress) "Pairing laptop..." else "Scan the code on your PC",
                fontSize = 21.sp,
                lineHeight = 27.sp,
                fontWeight = FontWeight.Bold,
                color = c.textPrimary,
                textAlign = TextAlign.Center
            )
            Spacer(Modifier.height(10.dp))
            Text(
                text = "Open PulseKey on Windows, go to Link & Pairing, enter your password, then tap above to aim.",
                fontSize = 13.5.sp,
                lineHeight = 19.sp,
                color = c.textMuted,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(horizontal = 16.dp)
            )
        }

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(52.dp)
                .clip(RoundedCornerShape(99.dp))
                .background(c.surface)
                .border(1.dp, c.borderStrong, RoundedCornerShape(99.dp))
                .clickable(enabled = !pairingInProgress) { onPasteClick() },
            contentAlignment = Alignment.Center
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.PhoneAndroid,
                    contentDescription = null,
                    tint = c.textPrimary,
                    modifier = Modifier.size(17.dp)
                )
                Text(
                    text = "Paste link instead",
                    fontSize = 14.5.sp,
                    fontWeight = FontWeight.SemiBold,
                    color = c.textPrimary
                )
            }
        }
    }
}

@Composable
private fun ProtectionScreen(
    state: ConnectionUiState,
    allPermsOk: Boolean,
    statusBanner: String,
    statusIsError: Boolean,
    onDismissBanner: () -> Unit,
    onToggleTheme: () -> Unit,
    onOpenPermissions: () -> Unit,
    onOpenRelay: () -> Unit,
    onToggleKeepAlive: (Boolean) -> Unit,
    onOpenAdvanced: () -> Unit,
    onSeeAllLogs: () -> Unit,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    val laptop = state.pairedLaptop

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 20.dp)
            .padding(top = 12.dp, bottom = 108.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(
                text = "Protection",
                fontSize = 29.sp,
                fontWeight = FontWeight.Bold,
                color = c.textPrimary
            )
            IconButton(
                onClick = onToggleTheme,
                modifier = Modifier
                    .size(38.dp)
                    .clip(CircleShape)
                    .background(c.surface)
                    .border(1.dp, c.border, CircleShape)
            ) {
                Icon(
                    imageVector = if (c.isDark) Icons.Outlined.LightMode else Icons.Outlined.DarkMode,
                    contentDescription = "Appearance",
                    tint = c.textPrimary,
                    modifier = Modifier.size(18.dp)
                )
            }
        }

        if (statusBanner.isNotBlank()) {
            Spacer(Modifier.height(12.dp))
            CleanBanner(statusBanner, statusIsError, onDismissBanner)
        }

        Spacer(Modifier.height(18.dp))

        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp),
            modifier = Modifier.fillMaxWidth()
        ) {
            Box(
                modifier = Modifier
                    .size(48.dp)
                    .clip(CircleShape)
                    .background(c.surface)
                    .border(1.dp, c.borderStrong, CircleShape),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Outlined.VerifiedUser,
                    contentDescription = null,
                    tint = c.textPrimary,
                    modifier = Modifier.size(22.dp)
                )
            }
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = if (allPermsOk) "Ready to unlock" else "Setup needed",
                    fontSize = 17.sp,
                    fontWeight = FontWeight.SemiBold,
                    color = c.textPrimary
                )
                Spacer(Modifier.height(2.dp))
                Text(
                    text = if (allPermsOk) "All permissions are on" else "Allow popup permission below",
                    fontSize = 13.5.sp,
                    color = if (allPermsOk) c.textMuted else c.amber
                )
            }
        }

        Spacer(Modifier.height(20.dp))

        // Grouped iOS Settings Card (exact Page 3)
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(20.dp))
                .background(c.surface)
                .border(1.dp, c.border, RoundedCornerShape(20.dp))
        ) {
            ProtectionSettingRow(
                title = "Permissions",
                trailingValue = if (allPermsOk) "All on" else "Setup",
                trailingColor = if (allPermsOk) c.textMuted else c.amber,
                onClick = onOpenPermissions
            )
            HorizontalDivider(thickness = 1.dp, color = c.border)
            ProtectionSettingRow(
                title = "Internet relay",
                trailingValue = if (laptop != null && laptop.relayUrl.isNotBlank()) "On" else "Off",
                trailingColor = c.textMuted,
                onClick = onOpenRelay
            )
            HorizontalDivider(thickness = 1.dp, color = c.border)
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f).padding(end = 12.dp)) {
                    Text("Keep-alive", fontSize = 15.sp, fontWeight = FontWeight.Medium, color = c.textPrimary)
                    Spacer(Modifier.height(2.dp))
                    Text("Pings every 13 min", fontSize = 12.5.sp, color = c.textMuted)
                }
                Switch(
                    checked = state.keepAliveEnabled,
                    onCheckedChange = onToggleKeepAlive,
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = c.priBtnFg,
                        checkedTrackColor = c.priBtnBg,
                        uncheckedThumbColor = c.textPrimary,
                        uncheckedTrackColor = c.surface2,
                        uncheckedBorderColor = c.borderStrong
                    )
                )
            }
            HorizontalDivider(thickness = 1.dp, color = c.border)
            ProtectionSettingRow(
                title = "Advanced",
                trailingValue = "",
                trailingColor = c.textMuted,
                onClick = onOpenAdvanced
            )
        }

        Spacer(Modifier.height(26.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text("Recent", fontSize = 17.sp, fontWeight = FontWeight.SemiBold, color = c.textPrimary)
            Text(
                text = "See all",
                fontSize = 13.5.sp,
                fontWeight = FontWeight.Medium,
                color = c.textMuted,
                maxLines = 1,
                softWrap = false,
                modifier = Modifier.clickable { onSeeAllLogs() }
            )
        }

        Spacer(Modifier.height(12.dp))

        // Recent list WITHOUT any dots!
        val recentEntries = remember(state.logs) { parseRecentEvents(state.logs) }
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(20.dp))
                .background(c.surface)
                .border(1.dp, c.border, RoundedCornerShape(20.dp))
        ) {
            if (recentEntries.isEmpty()) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Text("No recent events yet", fontSize = 14.sp, fontWeight = FontWeight.Medium, color = c.textPrimary)
                    Spacer(Modifier.height(2.dp))
                    Text("Activity appears when laptop connects or wakes", fontSize = 12.5.sp, color = c.textMuted)
                }
            } else {
                recentEntries.forEachIndexed { idx, ev ->
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.SpaceBetween
                    ) {
                        Column(modifier = Modifier.weight(1f).padding(end = 10.dp)) {
                            Text(ev.title, fontSize = 14.5.sp, fontWeight = FontWeight.Medium, color = c.textPrimary, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Spacer(Modifier.height(2.dp))
                            Text(ev.subtitle, fontSize = 12.5.sp, color = c.textMuted, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        if (ev.time.isNotBlank()) {
                            Text(ev.time, fontSize = 12.5.sp, color = c.textMuted, maxLines = 1, softWrap = false)
                        }
                    }
                    if (idx < recentEntries.lastIndex) {
                        HorizontalDivider(thickness = 1.dp, color = c.border)
                    }
                }
            }
        }
    }
}

@Composable
private fun ProtectionSettingRow(
    title: String,
    trailingValue: String,
    trailingColor: Color,
    onClick: () -> Unit
) {
    val c = LocalPulsePalette.current
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onClick() }
            .padding(horizontal = 16.dp, vertical = 15.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(title, fontSize = 15.sp, fontWeight = FontWeight.Medium, color = c.textPrimary)
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            if (trailingValue.isNotBlank()) {
                Text(
                    text = trailingValue,
                    fontSize = 14.sp,
                    color = trailingColor,
                    maxLines = 1,
                    softWrap = false
                )
            }
            Icon(
                imageVector = Icons.Default.ChevronRight,
                contentDescription = null,
                tint = c.textMuted,
                modifier = Modifier.size(18.dp)
            )
        }
    }
}

@Composable
private fun FloatingPillDock(
    activeTab: MainTab,
    onSelectTab: (MainTab) -> Unit,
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
                .padding(horizontal = 7.dp, vertical = 7.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            DockPillTab(
                label = "Devices",
                icon = Icons.Rounded.LaptopWindows,
                selected = activeTab == MainTab.DEVICES,
                onClick = { onSelectTab(MainTab.DEVICES) },
                modifier = Modifier.weight(1f)
            )
            DockPillTab(
                label = "Protection",
                icon = Icons.Rounded.VerifiedUser,
                selected = activeTab == MainTab.PROTECTION,
                onClick = { onSelectTab(MainTab.PROTECTION) },
                modifier = Modifier.weight(1f)
            )
        }
    }
}

@Composable
private fun DockPillTab(
    label: String,
    icon: ImageVector,
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    val c = LocalPulsePalette.current
    Row(
        modifier = modifier
            .height(44.dp)
            .clip(RoundedCornerShape(26.dp))
            .background(if (selected) c.surface2 else Color.Transparent)
            .clickable { onClick() },
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.Center
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = if (selected) c.textPrimary else c.textMuted,
            modifier = Modifier.size(18.dp)
        )
        Spacer(Modifier.width(7.dp))
        Text(
            text = label,
            fontSize = 13.5.sp,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Medium,
            color = if (selected) c.textPrimary else c.textMuted,
            maxLines = 1,
            softWrap = false
        )
    }
}

@Composable
private fun CleanBanner(message: String, isError: Boolean, onDismiss: () -> Unit) {
    val c = LocalPulsePalette.current
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(14.dp))
            .background(c.surface)
            .border(1.dp, if (isError) c.red.copy(alpha = 0.5f) else c.borderStrong, RoundedCornerShape(14.dp))
            .clickable { onDismiss() }
            .padding(horizontal = 14.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = message,
            fontSize = 13.sp,
            color = if (isError) c.red else c.textPrimary,
            fontWeight = FontWeight.Medium
        )
    }
}

@Composable
private fun PasteLinkDialog(
    pasteInput: String,
    pairingInProgress: Boolean,
    onPasteChange: (String) -> Unit,
    onPasteFromClipboard: () -> Unit,
    onConnect: () -> Unit,
    onDismiss: () -> Unit
) {
    val c = LocalPulsePalette.current
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = c.surface,
        title = { Text("Paste pairing link", color = c.textPrimary, fontWeight = FontWeight.Bold) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                OutlinedTextField(
                    value = pasteInput,
                    onValueChange = onPasteChange,
                    placeholder = { Text("pulsekey://pair?d=...", color = c.textMuted) },
                    maxLines = 3,
                    shape = RoundedCornerShape(12.dp),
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
                TextButton(onClick = onPasteFromClipboard, contentPadding = PaddingValues(0.dp)) {
                    Icon(Icons.Default.ContentPaste, contentDescription = null, tint = c.textPrimary, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(6.dp))
                    Text("Paste from Clipboard", color = c.textPrimary)
                }
            }
        },
        confirmButton = {
            TextButton(
                enabled = !pairingInProgress && pasteInput.isNotBlank(),
                onClick = onConnect
            ) {
                Text("Connect", color = c.textPrimary, fontWeight = FontWeight.Bold)
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text("Cancel", color = c.textMuted)
            }
        }
    )
}

@Composable
private fun PermissionsDialog(
    notifOk: Boolean,
    overlayOk: Boolean,
    fullScreenOk: Boolean,
    batteryOk: Boolean,
    onRequestNotif: () -> Unit,
    onOpenOverlay: () -> Unit,
    onOpenFullScreen: () -> Unit,
    onOpenBattery: () -> Unit,
    onDismiss: () -> Unit
) {
    val c = LocalPulsePalette.current
    val ctx = LocalContext.current
    var xiaomiDismissed by remember { mutableStateOf(PairingStore.isXiaomiHintDismissed(ctx)) }
    val isXiaomi = !xiaomiDismissed && (Build.MANUFACTURER.equals("Xiaomi", ignoreCase = true) ||
        Build.MANUFACTURER.equals("Redmi", ignoreCase = true) ||
        Build.MANUFACTURER.equals("POCO", ignoreCase = true))

    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = c.surface,
        title = { Text("Permissions", color = c.textPrimary, fontWeight = FontWeight.Bold) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                PermDialogRow("Popup sheet over other apps", overlayOk, "Allow", onOpenOverlay)
                PermDialogRow("Notifications fallback", notifOk, "Allow", onRequestNotif)
                PermDialogRow("Lock-screen wake intent", fullScreenOk, "Enable", onOpenFullScreen)
                PermDialogRow("Unrestricted battery", batteryOk, "Allow", onOpenBattery)
                if (isXiaomi) {
                    HorizontalDivider(thickness = 1.dp, color = c.border)
                    Text(
                        text = "Xiaomi HyperOS: Enable 'Display pop-up windows while running in background' & 'Show on Lock screen'",
                        fontSize = 12.sp,
                        color = c.textMuted
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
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
                        }) { Text("Open Xiaomi Perms", color = c.textPrimary) }
                        TextButton(onClick = {
                            PairingStore.setXiaomiHintDismissed(ctx, true)
                            xiaomiDismissed = true
                        }) { Text("Done", color = c.textMuted) }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text("Close", color = c.textPrimary, fontWeight = FontWeight.SemiBold)
            }
        }
    )
}

@Composable
private fun PermDialogRow(label: String, granted: Boolean, btn: String, onAction: () -> Unit) {
    val c = LocalPulsePalette.current
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            fontSize = 13.sp,
            color = if (granted) c.textMuted else c.textPrimary,
            modifier = Modifier.weight(1f)
        )
        if (granted) {
            Text("On", fontSize = 13.sp, color = c.green, fontWeight = FontWeight.SemiBold)
        } else {
            TextButton(onClick = onAction, contentPadding = PaddingValues(horizontal = 8.dp, vertical = 2.dp)) {
                Text(btn, color = c.amber, fontWeight = FontWeight.Bold)
            }
        }
    }
}

@Composable
private fun RelayConfigDialog(
    paired: Boolean,
    relayInput: String,
    onRelayChange: (String) -> Unit,
    onSave: () -> Unit,
    onDismiss: () -> Unit
) {
    val c = LocalPulsePalette.current
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = c.surface,
        title = { Text("Internet relay", color = c.textPrimary, fontWeight = FontWeight.Bold) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    text = "Allows unlock prompts over 4G/5G or outside Wi-Fi using E2EE WebSocket relay.",
                    fontSize = 12.5.sp,
                    color = c.textMuted
                )
                OutlinedTextField(
                    value = relayInput,
                    onValueChange = onRelayChange,
                    placeholder = { Text("wss://pulsekey-relay.onrender.com", color = c.textMuted) },
                    singleLine = true,
                    shape = RoundedCornerShape(12.dp),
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
            }
        },
        confirmButton = {
            TextButton(enabled = paired, onClick = onSave) {
                Text(if (paired) "Save" else "Pair Laptop First", color = c.textPrimary, fontWeight = FontWeight.Bold)
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text("Cancel", color = c.textMuted)
            }
        }
    )
}

@Composable
private fun AdvancedDeviceDialog(
    state: ConnectionUiState,
    onReconnect: () -> Unit,
    onOpenRelay: () -> Unit,
    onOpenAddLaptop: () -> Unit,
    onUnpair: () -> Unit,
    onDismiss: () -> Unit
) {
    val c = LocalPulsePalette.current
    val laptop = state.pairedLaptop
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = c.surface,
        title = { Text("Advanced", color = c.textPrimary, fontWeight = FontWeight.Bold) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (laptop != null) {
                    Text("PC: ${laptop.pcName}", fontSize = 13.sp, color = c.textPrimary, fontWeight = FontWeight.SemiBold)
                    Text("PC ID: ${laptop.pcId}", fontSize = 12.sp, fontFamily = FontFamily.Monospace, color = c.textMuted)
                    Text("LAN IPs: ${laptop.lanIps.joinToString(", ").ifBlank { "Scanning" }}", fontSize = 12.sp, color = c.textMuted)
                    Text("Vault: ${if (laptop.usesStrongBioCrypto) "Hardware StrongBox/TEE" else "Standard Biometric"}", fontSize = 12.sp, color = c.textMuted)
                    HorizontalDivider(thickness = 1.dp, color = c.border)
                    TextButton(onClick = onReconnect, contentPadding = PaddingValues(0.dp)) {
                        Text("Restart background listener", color = c.textPrimary)
                    }
                    TextButton(onClick = onOpenRelay, contentPadding = PaddingValues(0.dp)) {
                        Text("Configure Internet relay", color = c.textPrimary)
                    }
                    TextButton(onClick = onUnpair, contentPadding = PaddingValues(0.dp)) {
                        Text("Unpair ${laptop.pcName}", color = c.red, fontWeight = FontWeight.SemiBold)
                    }
                } else {
                    Text("No paired laptop stored on this phone.", fontSize = 13.sp, color = c.textMuted)
                    TextButton(onClick = onOpenAddLaptop, contentPadding = PaddingValues(0.dp)) {
                        Text("Pair a laptop now", color = c.textPrimary, fontWeight = FontWeight.SemiBold)
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text("Done", color = c.textPrimary, fontWeight = FontWeight.SemiBold)
            }
        }
    )
}

@Composable
private fun AllLogsDialog(logs: List<String>, onDismiss: () -> Unit) {
    val c = LocalPulsePalette.current
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = c.surface,
        title = { Text("Recent Activity", color = c.textPrimary, fontWeight = FontWeight.Bold) },
        text = {
            Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                Text(
                    text = if (logs.isEmpty()) "Waiting for activity..." else logs.joinToString("\n"),
                    fontSize = 11.5.sp,
                    fontFamily = FontFamily.Monospace,
                    color = c.textMuted,
                    lineHeight = 16.sp
                )
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text("Close", color = c.textPrimary, fontWeight = FontWeight.SemiBold)
            }
        }
    )
}

private data class RecentEventUi(val title: String, val subtitle: String, val time: String)

private fun parseRecentEvents(logs: List<String>): List<RecentEventUi> {
    if (logs.isEmpty()) return emptyList()
    return logs.takeLast(5).reversed().map { line ->
        // Typical log format from PulseKeyConnectionManager: "HH:mm:ss message..." or raw string
        val match = Regex("""^(\d{2}:\d{2})(?::\d{2})?\s+(.*)$""").find(line.trim())
        val time = match?.groupValues?.getOrNull(1) ?: ""
        val msg = match?.groupValues?.getOrNull(2)?.trim() ?: line.trim()
        val parts = msg.split(" · ", " - ", ": ", limit = 2)
        val title = parts[0].trim().take(48)
        val sub = if (parts.size > 1) parts[1].trim() else "PulseKey listener"
        RecentEventUi(title, sub, time)
    }
}
