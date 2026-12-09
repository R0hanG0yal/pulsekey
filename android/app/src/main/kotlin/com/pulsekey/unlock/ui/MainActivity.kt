package com.pulsekey.unlock.ui

import android.Manifest
import android.app.NotificationManager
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
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Fingerprint
import androidx.compose.material.icons.filled.QrCodeScanner
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import com.pulsekey.unlock.crypto.KeystoreVault
import com.pulsekey.unlock.crypto.PulseCrypto
import com.pulsekey.unlock.data.PairingStore
import com.pulsekey.unlock.network.PulseKeyConnectionManager
import com.pulsekey.unlock.network.QrPairPayload
import com.pulsekey.unlock.service.KeepAliveReceiver
import com.pulsekey.unlock.service.PulseKeyListenerService
import com.pulsekey.unlock.ui.theme.AmberWarn
import com.pulsekey.unlock.ui.theme.BgDark
import com.pulsekey.unlock.ui.theme.CardBorder
import com.pulsekey.unlock.ui.theme.CardDark
import com.pulsekey.unlock.ui.theme.CyanAccent
import com.pulsekey.unlock.ui.theme.GreenOk
import com.pulsekey.unlock.ui.theme.PulseKeyTheme
import com.pulsekey.unlock.ui.theme.RoseErr
import com.pulsekey.unlock.ui.theme.TextMuted
import com.pulsekey.unlock.ui.theme.TextPrimary

class MainActivity : FragmentActivity() {

    private var statusBanner by mutableStateOf("")
    private var statusIsError by mutableStateOf(false)
    private var pairingInProgress by mutableStateOf(false)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        PairingStore.init(this)
        if (PairingStore.loadLaptop(this) != null) {
            PulseKeyListenerService.ensureRunning(this)
        }

        setContent {
            PulseKeyTheme {
                val state by PairingStore.state.collectAsState()
                val ctx = LocalContext.current

                var showPasteDialog by remember { mutableStateOf(false) }
                var pasteInput by remember { mutableStateOf("") }
                var relayInput by remember(state.pairedLaptop?.relayUrl) {
                    mutableStateOf(state.pairedLaptop?.relayUrl ?: "")
                }

                val notifPermissionLauncher = rememberLauncherForActivityResult(
                    ActivityResultContracts.RequestPermission()
                ) { }

                val qrLauncher = rememberLauncherForActivityResult(ScanContract()) { result ->
                    val raw = result.contents
                    if (!raw.isNullOrBlank()) {
                        handleScannedPairingUri(raw)
                    }
                }

                fun launchQrScanner() {
                    val opts = ScanOptions().apply {
                        setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                        setPrompt("Scan the PulseKey QR code shown on your Windows laptop")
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
                        statusBanner = "Camera permission denied. Use 'Paste Pairing Link' instead."
                    }
                }

                Surface(modifier = Modifier.fillMaxSize(), color = BgDark) {
                    Column(
                        modifier = Modifier
                            .fillMaxSize()
                            .verticalScroll(rememberScrollState())
                            .padding(18.dp),
                        verticalArrangement = Arrangement.spacedBy(14.dp)
                    ) {
                        Spacer(Modifier.height(6.dp))
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                            Box(
                                modifier = Modifier
                                    .size(44.dp)
                                    .clip(RoundedCornerShape(12.dp))
                                    .background(CardDark)
                                    .border(1.dp, CyanAccent.copy(alpha = 0.4f), RoundedCornerShape(12.dp)),
                                contentAlignment = Alignment.Center
                            ) {
                                Icon(Icons.Default.Fingerprint, contentDescription = null, tint = CyanAccent, modifier = Modifier.size(26.dp))
                            }
                            Column {
                                Text("PulseKey", fontSize = 22.sp, fontWeight = FontWeight.Bold, color = TextPrimary)
                                Text("Unlock your laptop via fingerprint over LAN or Internet", fontSize = 13.sp, color = TextMuted)
                            }
                        }

                        if (statusBanner.isNotBlank()) {
                            Box(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clip(RoundedCornerShape(12.dp))
                                    .background(if (statusIsError) RoseErr.copy(alpha = 0.14f) else GreenOk.copy(alpha = 0.12f))
                                    .border(1.dp, if (statusIsError) RoseErr else GreenOk, RoundedCornerShape(12.dp))
                                    .padding(12.dp)
                            ) {
                                Text(statusBanner, color = if (statusIsError) RoseErr else GreenOk, fontSize = 13.sp)
                            }
                        }

                        // Permissions & Readiness Checklist Card
                        PermissionsCard(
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

                        val laptop = state.pairedLaptop
                        if (laptop == null) {
                            CardBox("Pair Windows Laptop") {
                                Text(
                                    "1. Open PulseKey Dashboard on your Windows laptop.\n" +
                                        "2. Verify your Windows password & generate the QR code.\n" +
                                        "3. Scan the QR code below and confirm with your fingerprint.",
                                    fontSize = 13.sp,
                                    color = TextMuted
                                )
                                Spacer(Modifier.height(14.dp))
                                Button(
                                    onClick = {
                                        if (ContextCompat.checkSelfPermission(ctx, Manifest.permission.CAMERA) ==
                                            PackageManager.PERMISSION_GRANTED
                                        ) {
                                            launchQrScanner()
                                        } else {
                                            cameraPermissionLauncher.launch(Manifest.permission.CAMERA)
                                        }
                                    },
                                    enabled = !pairingInProgress,
                                    modifier = Modifier.fillMaxWidth().height(50.dp),
                                    shape = RoundedCornerShape(12.dp),
                                    colors = ButtonDefaults.buttonColors(containerColor = CyanAccent, contentColor = Color(0xFF04131B))
                                ) {
                                    Icon(Icons.Default.QrCodeScanner, contentDescription = null)
                                    Spacer(Modifier.size(8.dp))
                                    Text(if (pairingInProgress) "Pairing..." else "Scan Laptop QR Code", fontWeight = FontWeight.Bold)
                                }
                                Spacer(Modifier.height(8.dp))
                                OutlinedButton(
                                    onClick = { showPasteDialog = true },
                                    enabled = !pairingInProgress,
                                    modifier = Modifier.fillMaxWidth().height(46.dp),
                                    shape = RoundedCornerShape(12.dp)
                                ) {
                                    Text("Paste Pairing Link Manually", color = TextPrimary)
                                }
                            }
                        } else {
                            CardBox("Paired Laptop: ${laptop.pcName}") {
                                StatusRow("PC ID", laptop.pcId, TextMuted)
                                StatusRow(
                                    "LAN Direct",
                                    if (state.lanConnected) "Connected (Instant)" else "Searching Wi-Fi...",
                                    if (state.lanConnected) GreenOk else AmberWarn
                                )
                                StatusRow(
                                    "Internet Relay",
                                    when {
                                        laptop.relayUrl.isBlank() -> "Not configured"
                                        state.relayConnected && state.pcOnlineOnRelay -> "Connected • Laptop Online"
                                        state.relayConnected -> "Connected • Laptop Sleeping/Offline"
                                        else -> "Connecting..."
                                    },
                                    when {
                                        laptop.relayUrl.isBlank() -> TextMuted
                                        state.relayConnected && state.pcOnlineOnRelay -> GreenOk
                                        state.relayConnected -> CyanAccent
                                        else -> AmberWarn
                                    }
                                )
                                StatusRow(
                                    "Biometric Key",
                                    if (laptop.usesStrongBioCrypto) "Hardware Keystore (Strong)" else "Standard Biometric",
                                    GreenOk
                                )

                                Spacer(Modifier.height(12.dp))
                                OutlinedTextField(
                                    value = relayInput,
                                    onValueChange = { relayInput = it },
                                    label = { Text("Internet Relay WebSocket URL") },
                                    placeholder = { Text("wss://your-relay.onrender.com") },
                                    singleLine = true,
                                    modifier = Modifier.fillMaxWidth()
                                )
                                Spacer(Modifier.height(10.dp))
                                Row(horizontalArrangement = Arrangement.spacedBy(10.dp), modifier = Modifier.fillMaxWidth()) {
                                    Button(
                                        onClick = {
                                            PairingStore.updateRelayUrl(ctx, relayInput)
                                            PulseKeyConnectionManager.restartLoops()
                                            KeepAliveReceiver.scheduleNext(ctx)
                                            statusIsError = false
                                            statusBanner = "Relay URL updated & 13-min keep-alive active."
                                        },
                                        modifier = Modifier.weight(1f),
                                        colors = ButtonDefaults.buttonColors(containerColor = CyanAccent, contentColor = Color(0xFF04131B))
                                    ) {
                                        Text("Save & Reconnect", fontWeight = FontWeight.Bold)
                                    }
                                    OutlinedButton(
                                        onClick = {
                                            PulseKeyListenerService.ensureRunning(ctx)
                                            PulseKeyConnectionManager.restartLoops()
                                            statusIsError = false
                                            statusBanner = "Service refreshed."
                                        }
                                    ) {
                                        Text("Sync", color = TextPrimary)
                                    }
                                }
                                Spacer(Modifier.height(8.dp))
                                OutlinedButton(
                                    onClick = {
                                        KeepAliveReceiver.cancel(ctx)
                                        PairingStore.clearLaptop(ctx)
                                        ctx.stopService(Intent(ctx, PulseKeyListenerService::class.java))
                                        statusIsError = false
                                        statusBanner = "Unpaired laptop."
                                    },
                                    modifier = Modifier.fillMaxWidth()
                                ) {
                                    Text("Unpair Laptop", color = RoseErr)
                                }
                            }
                        }

                        CardBox("Activity Log") {
                            val text = if (state.logs.isEmpty()) "Waiting for activity..." else state.logs.joinToString("\n")
                            Text(
                                text = text,
                                fontSize = 11.5.sp,
                                fontFamily = FontFamily.Monospace,
                                color = TextMuted
                            )
                        }
                    }
                }

                if (showPasteDialog) {
                    AlertDialog(
                        onDismissRequest = { showPasteDialog = false },
                        title = { Text("Paste Pairing Link") },
                        text = {
                            OutlinedTextField(
                                value = pasteInput,
                                onValueChange = { pasteInput = it },
                                label = { Text("pulsekey://pair?d=...") },
                                maxLines = 4
                            )
                        },
                        confirmButton = {
                            TextButton(onClick = {
                                showPasteDialog = false
                                handleScannedPairingUri(pasteInput)
                                pasteInput = ""
                            }) {
                                Text("Pair", color = CyanAccent)
                            }
                        },
                        dismissButton = {
                            TextButton(onClick = { showPasteDialog = false }) {
                                Text("Cancel")
                            }
                        }
                    )
                }
            }
        }
    }

    private fun handleScannedPairingUri(raw: String) {
        val qr = PulseKeyConnectionManager.parseQrUri(raw)
        if (qr == null) {
            statusIsError = true
            statusBanner = "Invalid PulseKey QR code / pairing link."
            return
        }
        enrollBiometricAndPair(qr)
    }

    private fun enrollBiometricAndPair(qr: QrPairPayload) {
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
                .setSubtitle("Hardware-locks your laptop unlock key to your fingerprint")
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
private fun PermissionsCard(
    onRequestNotif: () -> Unit,
    onOpenFullScreenSettings: () -> Unit,
    onDisableBatteryOpt: () -> Unit
) {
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

    if (notifOk && fullScreenOk && overlayOk && batteryUnrestricted && !isXiaomi) return

    CardBox("Required for Lock-Screen & AirPods-Style Popups") {
        if (!notifOk) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text("Notifications permission", color = AmberWarn, fontSize = 13.sp)
                TextButton(onClick = onRequestNotif) { Text("Allow", color = CyanAccent) }
            }
        }
        if (!overlayOk) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Popup sheet over other apps (AirPods-style)", color = AmberWarn, fontSize = 13.sp)
                    Text("Opens fingerprint sheet immediately without tapping notification", color = TextMuted, fontSize = 11.sp)
                }
                TextButton(onClick = {
                    runCatching {
                        ctx.startActivity(Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:${ctx.packageName}")))
                    }
                }) { Text("Allow", color = CyanAccent) }
            }
        }
        if (!fullScreenOk) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text("Full-screen wake permission", color = AmberWarn, fontSize = 13.sp)
                TextButton(onClick = onOpenFullScreenSettings) { Text("Enable", color = CyanAccent) }
            }
        }
        if (!batteryUnrestricted) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text("Unrestricted background battery", color = AmberWarn, fontSize = 13.sp)
                TextButton(onClick = onDisableBatteryOpt) { Text("Allow", color = CyanAccent) }
            }
        }
        if (isXiaomi) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Xiaomi HyperOS: Enable 'Show on Lock screen' & 'Background pop-ups'", color = CyanAccent, fontSize = 12.5.sp)
                    Text("Also turn on Autostart in App Info", color = TextMuted, fontSize = 11.sp)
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
                }) { Text("Open", color = CyanAccent) }
                TextButton(onClick = {
                    PairingStore.setXiaomiHintDismissed(ctx, true)
                    xiaomiDismissed = true
                }) { Text("Done", color = TextMuted) }
            }
        }
    }
}

@Composable
private fun CardBox(title: String, content: @Composable () -> Unit) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(CardDark)
            .border(1.dp, CardBorder, RoundedCornerShape(16.dp))
            .padding(16.dp)
    ) {
        Text(title, fontSize = 15.sp, fontWeight = FontWeight.Bold, color = TextPrimary)
        Spacer(Modifier.height(10.dp))
        content()
    }
}

@Composable
private fun StatusRow(label: String, value: String, valueColor: Color) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp),
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(label, fontSize = 13.sp, color = TextMuted)
        Text(value, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, color = valueColor)
    }
}
