# PulseKey — Unlock Your Windows Laptop with Your Phone's Fingerprint

PulseKey is a self-hosted, end-to-end encrypted remote biometric unlock system inspired by PulseUnlock (`MeisApps/pcbu-desktop`). It works automatically over **both local Wi-Fi (LAN)** and **the Internet** via a lightweight zero-knowledge WebSocket relay.

When you open your laptop lid (or wake the lock screen), `PulseKeyService` detects the wake/lock event, sends an authenticated E2EE challenge to your Android phone, wakes your phone with a fingerprint unlock screen, and unlocks Windows immediately once your fingerprint is verified.

---

## Architecture

1. **`windows/` — Native x64 Windows Integration**
   - **`PulseKeyCredProvider.dll`** (`windows/cred-provider/`): 64-bit Windows Credential Provider COM DLL (`ICredentialProvider`, `ICredentialProviderCredential2`, `ICredentialProviderSetUserArray`) loaded by `LogonUI.exe`.
   - **`PulseKeyService.exe`** (`windows/service/`): Background Windows Service (`LocalSystem`) listening to lid-open (`GUID_LIDSWITCH_STATE_CHANGE`), display wake (`GUID_CONSOLE_DISPLAY_STATE`), sleep resume (`PBT_APMRESUMESUSPEND`), and session lock/unlock (`WTS_SESSION_LOCK` / `WTS_SESSION_UNLOCK`), communicating over LAN WebSocket/UDP and Internet Relay WSS.
   - **`PulseKeyManager.exe`** (`windows/desktop-ui/`): System tray app + local authenticated Web Dashboard (`127.0.0.1`) with offline SVG QR code generation, Windows password verification (`LogonUserW`), UAC-elevated service/provider installer, and live logs.
2. **`android/` — Native Android App (`com.pulsekey.unlock`)**
   - Kotlin + Jetpack Compose + Material 3 + `BiometricPrompt`.
   - Hardware-backed Android Keystore AES-256-GCM key bound to `AUTH_BIOMETRIC_STRONG`.
   - Persistent `remoteMessaging` Foreground Service maintaining simultaneous LAN + Internet Relay WebSocket connections.
   - `UnlockActivity` configured with `setShowWhenLocked(true)`, `setTurnScreenOn(true)`, and `USE_FULL_SCREEN_INTENT`.
3. **`relay-server/` — Zero-Knowledge Blind Relay**
   - Lightweight Node.js WebSocket + `/health` relay (`src/server.js`) with `Dockerfile` and `render.yaml` for free cloud deployment (Render, Railway, Fly.io, Koyeb, VPS, or Cloudflare Tunnel).
   - Buffers active challenges briefly (60s TTL) across sleep/wake reconnects and never sees plaintext passwords or keys.

### Security Model
- **Your Windows password never leaves your laptop.** During pairing, the phone generates a 256-bit `K_unlock` secret locked inside Android Keystore behind your fingerprint (`BiometricPrompt.CryptoObject`).
- On the laptop, your Windows password is encrypted locally using `AES-256-GCM(K_unlock)` wrapped in Windows DPAPI (`CRYPTPROTECT_LOCAL_MACHINE`) and protected by a `SYSTEM` + `Administrators` NTFS ACL (`C:\ProgramData\PulseKey\vault.dat`). Then `K_unlock` is wiped from the laptop.
- Every unlock uses fresh ephemeral **ECDH P-256** + **HKDF-SHA256** + **AES-256-GCM** and **ECDSA P-256** device signatures.

---

## Quick Setup Guide

### Step 1: Host the Internet Relay (Render Blueprint + Keep-Alive)
Deploy `relay-server/` on Render Free Tier using the root [render.yaml](render.yaml):
1. In Render Dashboard, click **New → Blueprint** and select your GitHub repo (`https://github.com/R0hanG0yal/pulsekey`).
2. Render automatically deploys `pulsekey-relay` (Node.js Free plan, `rootDir: relay-server`, health check `/health`) and gives you a URL like `wss://pulsekey-relay.onrender.com`.
3. **Keeping Render Free Tier Warm (no 15-minute sleep):**
   - Your **Android phone** (`KeepAliveReceiver` via `AlarmManager.setAndAllowWhileIdle`) and **Windows service** (`PulseKeyService`) both automatically send an HTTPS `GET /health` request every **13 minutes** (and WebSocket `PING` every 20–25s).
   - As an extra cloud backup (even if both devices are offline), open your GitHub repo **Settings → Secrets and variables → Actions → Variables** and add `PULSEKEY_RELAY_HEALTH_URL = https://<your-render-service>.onrender.com/health` — [keep-relay-warm.yml](.github/workflows/keep-relay-warm.yml) will ping it on a `*/14 * * * *` cron schedule.

*(If you skip the Relay URL, PulseKey still works automatically over local Wi-Fi / LAN.)*

### Step 2: Build & Install on Your Windows Laptop
Built binaries are in `windows/build/`:
- `windows/build/PulseKeyCredProvider.dll`
- `windows/build/PulseKeyService.exe`
- `windows/build/PulseKeyManager.exe`

To rebuild from source:
```powershell
.\windows\build.ps1
```
To install & start the service + lock screen provider (requires Administrator UAC):
```powershell
.\windows\install.ps1
```
Or launch `windows/build/PulseKeyManager.exe` and click **Install / Repair Windows Integration** in the dashboard.

### Step 3: Install the Android App on Your Phone
Built debug APK:
- `android/app/build/outputs/apk/debug/app-debug.apk`

Install via USB (`adb`) or copy the APK to your phone and open it:
```powershell
& "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe" install -r ".\android\app\build\outputs\apk\debug\app-debug.apk"
```
In the Android app, grant:
1. **Notifications** (`POST_NOTIFICATIONS`)
2. **Full-screen wake notifications** (`USE_FULL_SCREEN_INTENT` — allows waking the lock screen when your laptop lid opens)
3. **Unrestricted battery usage** (prevents Android Doze from sleeping the background Internet listener)

### Step 4: Pair & Unlock
1. Open **PulseKey Dashboard** on your laptop (from the system tray icon or `C:\Program Files\PulseKey\PulseKeyManager.exe`).
2. Paste your Internet Relay URL (e.g. `wss://your-relay.onrender.com`), ensure **"Auto-prompt phone when laptop lid opens or lock screen wakes"** is checked, and click **Save & Connect**.
3. Enter your **Windows account password** and click **Verify Password & Generate QR**.
4. Open **PulseKey** on your phone, tap **Scan Laptop QR Code**, scan the QR code, and confirm with your fingerprint.
5. Click **Test Fingerprint Prompt Now** on the dashboard (or close and open your laptop lid / press `Win+L` and wake the screen!).

> **Note for Microsoft Account users:** Make sure your Windows account accepts password sign-in (`Settings -> Accounts -> Sign-in options -> disable "For improved security, only allow Windows Hello sign-in for Microsoft accounts on this device"` if Windows Hello-only is turned on).

---

## Running Automated Tests

- **Relay Server (`relay-server/`)**:
  ```powershell
  cd relay-server; npm test
  ```
- **Windows Crypto, Networking, COM Provider, QR & Service E2E (`windows/`)**:
  ```powershell
  .\windows\run_tests.ps1
  ```
- **Android Unit Tests & APK Build (`android/`)**:
  ```powershell
  cd android; .\gradlew.bat testDebugUnitTest assembleDebug
  ```
