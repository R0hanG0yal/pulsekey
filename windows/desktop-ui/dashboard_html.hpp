#pragma once

namespace pulsekey::ui {

inline constexpr const char* DASHBOARD_HTML = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1"/>
<title>PulseKey — Remote Fingerprint Unlock</title>
<style>
  :root {
    --bg: #080d1a;
    --card: #0f172a;
    --card2: #131f38;
    --border: #1e293b;
    --text: #f1f5f9;
    --muted: #94a3b8;
    --accent: #22d3ee;
    --accent2: #06b6d4;
    --ok: #34d399;
    --warn: #fbbf24;
    --err: #fb7185;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0;
    background: radial-gradient(circle at top right, #0e2439 0%, var(--bg) 55%);
    color: var(--text);
    font-family: "Segoe UI", system-ui, -apple-system, sans-serif;
    line-height: 1.45;
  }
  .wrap { max-width: 980px; margin: 0 auto; padding: 24px 20px 48px; }
  header {
    display: flex; align-items: center; justify-content: space-between;
    gap: 16px; margin-bottom: 22px; flex-wrap: wrap;
  }
  .brand { display: flex; align-items: center; gap: 14px; }
  .logo {
    width: 44px; height: 44px; border-radius: 12px;
    background: linear-gradient(135deg, #0891b2, #1e293b);
    border: 1px solid rgba(34,211,238,0.4);
    display: grid; place-items: center;
    box-shadow: 0 0 24px rgba(34,211,238,0.2);
  }
  h1 { font-size: 20px; margin: 0; font-weight: 700; letter-spacing: -0.01em; }
  .sub { font-size: 13px; color: var(--muted); }
  .pills { display: flex; gap: 8px; flex-wrap: wrap; }
  .pill {
    display: inline-flex; align-items: center; gap: 7px;
    padding: 6px 12px; border-radius: 999px; font-size: 12px; font-weight: 600;
    background: var(--card); border: 1px solid var(--border);
  }
  .dot { width: 8px; height: 8px; border-radius: 50%; background: var(--muted); }
  .dot.ok { background: var(--ok); box-shadow: 0 0 8px var(--ok); }
  .dot.warn { background: var(--warn); box-shadow: 0 0 8px var(--warn); }
  .dot.err { background: var(--err); }

  .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(300px, 1fr)); gap: 16px; }
  .card {
    background: rgba(15, 23, 42, 0.9);
    border: 1px solid var(--border);
    border-radius: 16px;
    padding: 18px 20px;
    box-shadow: 0 12px 30px rgba(0,0,0,0.25);
  }
  .card h2 { font-size: 15px; margin: 0 0 10px; color: #e2e8f0; display: flex; align-items: center; justify-content: space-between; }
  .row { display: flex; justify-content: space-between; align-items: center; padding: 6px 0; font-size: 13px; border-bottom: 1px solid rgba(30,41,59,0.5); }
  .row:last-of-type { border-bottom: none; }
  .k { color: var(--muted); }
  .v { font-weight: 600; text-align: right; max-width: 62%; word-break: break-word; }

  label { display: block; font-size: 12px; color: var(--muted); margin: 12px 0 5px; font-weight: 600; }
  input[type="text"], input[type="password"] {
    width: 100%; padding: 10px 12px; border-radius: 10px;
    border: 1px solid var(--border); background: #091020; color: var(--text);
    font-size: 13px; outline: none; transition: border-color .15s;
  }
  input:focus { border-color: var(--accent); }
  .check { display: flex; align-items: center; gap: 8px; margin-top: 10px; font-size: 13px; color: #cbd5e1; cursor: pointer; }
  .btns { display: flex; gap: 10px; flex-wrap: wrap; margin-top: 14px; }
  button {
    border: none; border-radius: 10px; padding: 10px 15px; font-size: 13px; font-weight: 600;
    cursor: pointer; transition: transform .08s, opacity .15s;
  }
  button:active { transform: scale(0.98); }
  button:disabled { opacity: 0.5; cursor: not-allowed; }
  .btn-primary { background: linear-gradient(135deg, var(--accent), var(--accent2)); color: #05131c; }
  .btn-secondary { background: #1e293b; color: var(--text); border: 1px solid #334155; }
  .btn-danger { background: rgba(251,113,133,0.14); color: #fda4af; border: 1px solid rgba(251,113,133,0.35); }

  .banner {
    margin-bottom: 16px; padding: 14px 18px; border-radius: 14px;
    background: rgba(251, 191, 36, 0.1); border: 1px solid rgba(251, 191, 36, 0.35);
    display: flex; align-items: center; justify-content: space-between; gap: 14px; flex-wrap: wrap;
  }
  .banner.ok {
    background: rgba(52, 211, 153, 0.08); border-color: rgba(52, 211, 153, 0.25);
  }
  .banner-msg { font-size: 13px; }
  .qr-box {
    margin-top: 14px; padding: 16px; border-radius: 14px; background: #0a1222;
    border: 1px dashed rgba(34,211,238,0.45); text-align: center;
  }
  .qr-frame {
    display: inline-block; background: #ffffff; padding: 12px; border-radius: 12px;
    box-shadow: 0 8px 25px rgba(0,0,0,0.35);
  }
  .code-copy {
    margin-top: 10px; font-family: Consolas, monospace; font-size: 11px; color: var(--muted);
    background: #060b16; padding: 8px; border-radius: 8px; word-break: break-all;
    max-height: 70px; overflow-y: auto; text-align: left;
  }
  .msg { margin-top: 10px; font-size: 12.5px; min-height: 18px; }
  .msg.ok { color: var(--ok); }
  .msg.err { color: var(--err); }
  .logs {
    margin-top: 16px; background: #050912; border: 1px solid var(--border);
    border-radius: 12px; padding: 12px; font-family: Consolas, monospace;
    font-size: 11.5px; color: #cbd5e1; max-height: 220px; overflow-y: auto; white-space: pre-wrap;
  }
</style>
</head>
<body>
<div class="wrap">
  <header>
    <div class="brand">
      <div class="logo">
        <svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="#22d3ee" stroke-width="2" stroke-linecap="round">
          <path d="M12 11a2 2 0 0 1 2 2c0 2.5-.5 4.5-1.5 6.5"/>
          <path d="M8.5 11.5A4 4 0 0 1 16 13c0 2-.5 3.8-1.2 5.4"/>
          <path d="M5.5 11a7 7 0 0 1 13.5-1c.5 2 .3 4.3-.4 6.5"/>
          <path d="M9.5 16c-.3 1.2-.8 2.3-1.5 3.2"/>
        </svg>
      </div>
      <div>
        <h1>PulseKey Unlock</h1>
        <div class="sub">Unlock this Windows laptop automatically using your phone's fingerprint over LAN or Internet</div>
      </div>
    </div>
    <div class="pills">
      <div class="pill"><span id="dotService" class="dot"></span><span id="lblService">Service</span></div>
      <div class="pill"><span id="dotLan" class="dot"></span><span id="lblLan">LAN</span></div>
      <div class="pill"><span id="dotRelay" class="dot"></span><span id="lblRelay">Internet Relay</span></div>
      <div class="pill"><span id="dotPhone" class="dot"></span><span id="lblPhone">Phone</span></div>
    </div>
  </header>

  <div id="installBanner" class="banner">
    <div class="banner-msg" id="installMsg">Checking Windows Service &amp; Lock Screen Credential Provider...</div>
    <div class="btns" style="margin-top:0">
      <button class="btn-primary" onclick="doInstall()">Install / Repair Windows Integration</button>
      <button class="btn-danger" onclick="doUninstall()">Uninstall</button>
    </div>
  </div>

  <div class="grid">
    <div class="card">
      <h2>Phone Pairing &amp; Windows Account</h2>
      <div id="pairedBox" style="display:none">
        <div class="row"><span class="k">Paired Phone</span><span class="v" id="valPhoneName">—</span></div>
        <div class="row"><span class="k">Phone ID</span><span class="v" id="valPhoneId">—</span></div>
        <div class="row"><span class="k">Windows User</span><span class="v" id="valPairedUser">—</span></div>
        <div class="row"><span class="k">Test Status</span><span class="v" id="valTestStatus">—</span></div>
        <div class="btns">
          <button class="btn-primary" onclick="testUnlock()">Test Fingerprint Prompt Now</button>
          <button class="btn-danger" onclick="unpairPhone()">Unpair Phone</button>
        </div>
      </div>

      <div id="pairFormBox">
        <div class="row"><span class="k">Detected Account</span><span class="v" id="valCurrentUser">—</span></div>
        <label for="winPass">Windows Account Password (verified locally, encrypted with your phone's key)</label>
        <input id="winPass" type="password" placeholder="Enter your Windows sign-in password"/>
        <div class="btns">
          <button id="btnStartPair" class="btn-primary" onclick="startPairing()">Verify Password &amp; Generate QR</button>
        </div>
        <div class="sub" style="margin-top:8px">
          Your password never leaves this laptop. It is encrypted locally and unlocked only by your phone's hardware fingerprint.
        </div>
      </div>

      <div id="qrBox" class="qr-box" style="display:none">
        <div class="sub" style="margin-bottom:10px; color:#e2e8f0">Scan this QR code in the <b>PulseKey Android app</b> (<span id="qrTimer">180s</span>)</div>
        <div id="qrTarget" class="qr-frame"></div>
        <div class="code-copy" id="qrUriText"></div>
        <div class="btns" style="justify-content:center">
          <button class="btn-secondary" onclick="copyPairUri()">Copy Pairing Link</button>
        </div>
      </div>
      <div id="pairMsg" class="msg"></div>
    </div>

    <div class="card">
      <h2>Connectivity (LAN + Internet Relay)</h2>
      <div class="row"><span class="k">PC Name</span><span class="v" id="valPcName">—</span></div>
      <div class="row"><span class="k">PC ID</span><span class="v" id="valPcId">—</span></div>
      <div class="row"><span class="k">LAN Endpoints</span><span class="v" id="valLanIps">—</span></div>

      <label for="relayUrl">Internet Relay WebSocket URL (for unlocking over 4G/5G/external Wi-Fi)</label>
      <input id="relayUrl" type="text" placeholder="wss://pulsekey-relay.onrender.com"/>
      <label class="check">
        <input id="chkAutoLid" type="checkbox" checked/>
        Auto-prompt phone when laptop lid opens or lock screen wakes
      </label>
      <label class="check">
        <input id="chkCredUi" type="checkbox"/>
        Also show PulseKey on UAC / app credential prompts
      </label>
      <div class="btns">
        <button class="btn-primary" onclick="saveConfig()">Save &amp; Connect</button>
      </div>
      <div id="cfgMsg" class="msg"></div>
    </div>
  </div>

  <div class="card" style="margin-top:16px">
    <h2>Service Activity Log <button class="btn-secondary" style="padding:4px 10px; font-size:11px" onclick="refreshStatus()">Refresh</button></h2>
    <div id="logBox" class="logs">Waiting for status...</div>
  </div>
</div>

<script>
const TOKEN = new URLSearchParams(location.search).get('token') || '';
let currentUser = null;
let currentPairUri = '';
let qrExpireAt = 0;

async function api(path, body = null) {
  const res = await fetch(path + (path.includes('?') ? '&' : '?') + 'token=' + encodeURIComponent(TOKEN), {
    method: body ? 'POST' : 'GET',
    headers: body ? { 'Content-Type': 'application/json', 'X-PulseKey-Token': TOKEN } : { 'X-PulseKey-Token': TOKEN },
    body: body ? JSON.stringify(body) : undefined,
  });
  return res.json();
}

function setDot(id, state, labelId, text) {
  const d = document.getElementById(id);
  d.className = 'dot ' + (state || '');
  if (labelId && text) document.getElementById(labelId).textContent = text;
}

function showMsg(id, text, isErr) {
  const el = document.getElementById(id);
  el.textContent = text || '';
  el.className = 'msg ' + (text ? (isErr ? 'err' : 'ok') : '');
}

let cfgLoadedOnce = false;
async function refreshStatus() {
  try {
    const s = await api('/api/status');
    const svcOk = !!s.serviceRunning;
    const credOk = !!s.credProviderRegistered;
    const banner = document.getElementById('installBanner');
    if (svcOk && credOk) {
      banner.className = 'banner ok';
      document.getElementById('installMsg').textContent = 'Windows Service & Lock Screen Credential Provider are installed and active.';
    } else {
      banner.className = 'banner';
      document.getElementById('installMsg').textContent =
        'Setup incomplete: ' + (!svcOk ? 'Service not running. ' : '') + (!credOk ? 'Lock screen provider not registered.' : '');
    }

    setDot('dotService', svcOk ? 'ok' : 'err', 'lblService', svcOk ? 'Service: Running' : 'Service: Stopped');
    setDot('dotLan', (s.lanClients > 0) ? 'ok' : (svcOk ? 'warn' : 'err'), 'lblLan',
           s.lanClients > 0 ? ('LAN: ' + s.lanClients + ' connected') : ('LAN: Port ' + (s.lanPort || 49820)));
    setDot('dotRelay', s.relayConnected ? 'ok' : (s.relayUrl ? 'warn' : ''), 'lblRelay',
           s.relayConnected ? 'Relay: Connected' : (s.relayUrl ? 'Relay: Connecting' : 'Relay: Not set'));
    const phoneOnline = (s.lanClients > 0) || !!s.relayPeerOnline;
    setDot('dotPhone', s.paired ? (phoneOnline ? 'ok' : 'warn') : '', 'lblPhone',
           !s.paired ? 'Phone: Unpaired' : (phoneOnline ? 'Phone: Online' : 'Phone: Offline'));

    currentUser = s.currentUser || null;
    document.getElementById('valCurrentUser').textContent = currentUser
      ? ((currentUser.domain ? currentUser.domain + '\\' : '') + currentUser.username) : 'Unknown';
    document.getElementById('valPcName').textContent = s.pcName || '—';
    document.getElementById('valPcId').textContent = s.pcId || '—';
    document.getElementById('valLanIps').textContent = (s.lanIps || []).map(ip => ip + ':' + (s.lanPort || 49820)).join(', ') || 'No Wi-Fi/LAN IP';

    if (!cfgLoadedOnce && s.serviceRunning) {
      cfgLoadedOnce = true;
      document.getElementById('relayUrl').value = s.relayUrl || 'wss://pulsekey-relay.onrender.com';
      document.getElementById('chkAutoLid').checked = s.autoPromptOnLid !== false;
      document.getElementById('chkCredUi').checked = !!s.enableCredUi;
    }

    const pairedBox = document.getElementById('pairedBox');
    const pairFormBox = document.getElementById('pairFormBox');
    if (s.paired) {
      pairedBox.style.display = 'block';
      pairFormBox.style.display = 'none';
      document.getElementById('qrBox').style.display = 'none';
      currentPairUri = '';
      document.getElementById('valPhoneName').textContent = s.phoneName || 'Android Phone';
      document.getElementById('valPhoneId').textContent = s.phoneId || '—';
      document.getElementById('valPairedUser').textContent = s.pairedUser || '—';
      document.getElementById('valTestStatus').textContent = s.lastTestResult || 'Ready';
    } else {
      pairedBox.style.display = 'none';
      pairFormBox.style.display = 'block';
    }

    if (s.logs && s.logs.length) {
      document.getElementById('logBox').textContent = s.logs.join('\n');
    } else if (!svcOk) {
      document.getElementById('logBox').textContent = 'Install and start the Windows Service to view live events.';
    }
  } catch (e) {
    setDot('dotService', 'err', 'lblService', 'Dashboard Disconnected');
    document.getElementById('installBanner').className = 'banner';
    document.getElementById('installMsg').textContent = 'Lost connection to PulseKeyManager tray app. Close this window and reopen PulseKeyManager.exe.';
  }
}

async function doInstall() {
  showMsg('pairMsg', 'Requesting administrator approval to install service & lock screen provider...', false);
  try {
    const r = await api('/api/install', {});
    showMsg('pairMsg', r.ok ? 'Installation completed!' : (r.error || 'Install failed'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('pairMsg', 'Connection to PulseKeyManager lost: ' + (e.message || e), true);
  }
}

async function doUninstall() {
  if (!confirm('Uninstall PulseKey Service and Lock Screen Credential Provider?')) return;
  try {
    const r = await api('/api/uninstall', {});
    showMsg('pairMsg', r.ok ? 'Uninstalled cleanly.' : (r.error || 'Uninstall failed'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('pairMsg', 'Connection error: ' + (e.message || e), true);
  }
}

function normalizeRelayInput() {
  let relayUrl = document.getElementById('relayUrl').value.trim();
  if (relayUrl.startsWith('https://')) relayUrl = 'wss://' + relayUrl.slice(8);
  else if (relayUrl.startsWith('http://')) relayUrl = 'ws://' + relayUrl.slice(7);
  else if (relayUrl && !relayUrl.startsWith('wss://') && !relayUrl.startsWith('ws://')) relayUrl = 'wss://' + relayUrl;
  relayUrl = relayUrl.replace(/\/+$/, '');
  document.getElementById('relayUrl').value = relayUrl;
  return relayUrl;
}

async function saveConfig() {
  const relayUrl = normalizeRelayInput();
  if (relayUrl && /\s/.test(relayUrl)) {
    showMsg('cfgMsg', 'Relay URL cannot contain spaces.', true);
    return;
  }
  const autoPromptOnLid = document.getElementById('chkAutoLid').checked;
  const enableCredUi = document.getElementById('chkCredUi').checked;
  try {
    const r = await api('/api/config', { relayUrl, autoPromptOnLid, enableCredUi });
    showMsg('cfgMsg', r.ok ? 'Configuration saved and applied.' : (r.error || 'Failed to save config'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('cfgMsg', 'Connection lost to PulseKeyManager: reopen the dashboard.', true);
  }
}

async function startPairing() {
  const password = document.getElementById('winPass').value;
  if (!password) {
    showMsg('pairMsg', 'Please enter your Windows password.', true);
    return;
  }
  const relayUrl = normalizeRelayInput();
  if (relayUrl && /\s/.test(relayUrl)) {
    showMsg('pairMsg', 'Fix the Relay URL (contains spaces) before pairing.', true);
    return;
  }
  const btn = document.getElementById('btnStartPair');
  btn.disabled = true;
  showMsg('pairMsg', 'Verifying Windows password & starting pairing session (approve UAC prompt if shown)...', false);
  try {
    const r = await api('/api/pair/start', { password, relayUrl });
    document.getElementById('winPass').value = '';
    if (!r.ok) {
      showMsg('pairMsg', r.error || 'Pairing failed', true);
      return;
    }
    currentPairUri = r.pairUri;
    qrExpireAt = Date.now() + (r.expiresInSec || 600) * 1000;
    document.getElementById('qrUriText').textContent = currentPairUri;
    document.getElementById('qrTarget').innerHTML = renderQrSvg(currentPairUri, 240);
    document.getElementById('qrBox').style.display = 'block';
    updateQrCountdown();
    showMsg('pairMsg', 'QR Code ready! Scan with your Android PulseKey app.', false);
  } catch (e) {
    showMsg('pairMsg', 'Dashboard disconnected from PulseKeyManager.exe. Close this window and reopen PulseKeyManager.', true);
  } finally {
    btn.disabled = false;
  }
}

function updateQrCountdown() {
  if (!currentPairUri) return;
  const leftMs = qrExpireAt - Date.now();
  if (leftMs <= 0) {
    currentPairUri = '';
    document.getElementById('qrBox').style.display = 'none';
    showMsg('pairMsg', 'QR code expired. Enter your Windows password and generate a new QR code.', true);
    return;
  }
  const leftSec = Math.ceil(leftMs / 1000);
  const mins = Math.floor(leftSec / 60);
  const secs = String(leftSec % 60).padStart(2, '0');
  document.getElementById('qrTimer').textContent = `${mins}:${secs}`;
}

async function unpairPhone() {
  if (!confirm('Unpair your phone and delete stored unlock vault?')) return;
  try {
    const r = await api('/api/unpair', {});
    showMsg('pairMsg', r.ok ? 'Unpaired successfully.' : (r.error || 'Failed to unpair'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('pairMsg', 'Connection lost: reopen PulseKeyManager.', true);
  }
}

async function testUnlock() {
  try {
    const r = await api('/api/test-unlock', {});
    showMsg('pairMsg', r.ok ? 'Prompt sent! Check your phone for fingerprint popup.' : (r.error || 'Test failed'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('pairMsg', 'Connection lost: reopen PulseKeyManager.', true);
  }
}

function copyPairUri() {
  if (!currentPairUri) return;
  navigator.clipboard.writeText(currentPairUri);
  showMsg('pairMsg', 'Pairing link copied to clipboard.', false);
}

setInterval(() => {
  refreshStatus();
  updateQrCountdown();
}, 1000);
refreshStatus();

// ---- Self-contained QR Code Encoder (Byte Mode, ECC Level L, Versions 1..20) ----
const QR_CAP_L = [0,17,32,53,78,106,134,154,192,230,271,321,367,425,458,520,586,644,718,792,858];
const QR_TOTAL_CW = [0,26,44,70,100,134,172,196,242,292,346,404,466,532,581,655,733,815,901,991,1085];
const QR_EC_PER_BLK = [0,7,10,15,20,26,18,20,24,30,18,20,24,26,30,22,24,28,30,28,28];
const QR_BLK_SPEC = [
  null,
  [[1,19]], [[1,34]], [[1,55]], [[1,80]], [[1,108]],
  [[2,68]], [[2,78]], [[2,97]], [[2,116]], [[2,68],[2,69]],
  [[4,81]], [[2,92],[2,93]], [[4,107]], [[3,115],[1,116]], [[5,87],[1,88]],
  [[5,98],[1,99]], [[1,107],[5,108]], [[5,120],[1,121]], [[3,113],[4,114]], [[3,107],[5,108]]
];
const QR_ALIGN = [
  [], [], [6,18], [6,22], [6,26], [6,30], [6,34],
  [6,22,38], [6,24,42], [6,26,46], [6,28,50], [6,30,54], [6,32,58], [6,34,62],
  [6,26,46,66], [6,26,48,70], [6,26,50,74], [6,30,54,78], [6,30,56,82], [6,30,58,86], [6,34,62,90]
];

const GF_EXP = new Uint8Array(512);
const GF_LOG = new Uint8Array(256);
(() => {
  let x = 1;
  for (let i = 0; i < 255; i++) {
    GF_EXP[i] = x;
    GF_LOG[x] = i;
    x <<= 1;
    if (x & 0x100) x ^= 0x11d;
  }
  for (let i = 255; i < 512; i++) GF_EXP[i] = GF_EXP[i - 255];
})();
function gfMul(a, b) { return (a === 0 || b === 0) ? 0 : GF_EXP[GF_LOG[a] + GF_LOG[b]]; }
function rsGenerator(deg) {
  let poly = [1];
  for (let i = 0; i < deg; i++) {
    const next = new Array(poly.length + 1).fill(0);
    const root = GF_EXP[i];
    for (let j = 0; j < poly.length; j++) {
      next[j] ^= poly[j];
      next[j + 1] ^= gfMul(poly[j], root);
    }
    poly = next;
  }
  return poly;
}
function rsRemainder(data, ecLen) {
  const gen = rsGenerator(ecLen);
  const buf = data.concat(new Array(ecLen).fill(0));
  for (let i = 0; i < data.length; i++) {
    const coef = buf[i];
    if (coef !== 0) {
      for (let j = 0; j < gen.length; j++) buf[i + j] ^= gfMul(gen[j], coef);
    }
  }
  return buf.slice(data.length);
}
function bchFormat(val) {
  let d = val << 10;
  const g = 0x537;
  for (let i = 14; i >= 10; i--) if ((d >> i) & 1) d ^= g << (i - 10);
  return ((val << 10) | d) ^ 0x5412;
}
function bchVersion(ver) {
  let d = ver << 12;
  const g = 0x1f25;
  for (let i = 17; i >= 12; i--) if ((d >> i) & 1) d ^= g << (i - 12);
  return (ver << 12) | d;
}

function makeQrMatrix(text) {
  const bytes = Array.from(new TextEncoder().encode(text));
  let ver = 1;
  while (ver <= 20 && bytes.length > QR_CAP_L[ver]) ver++;
  if (ver > 20) throw new Error('Data too long for QR');

  const specs = QR_BLK_SPEC[ver];
  const ecPerBlk = QR_EC_PER_BLK[ver];
  let totalDataCw = 0;
  for (const [cnt, dcw] of specs) totalDataCw += cnt * dcw;

  const bits = [];
  const pushBits = (val, len) => { for (let i = len - 1; i >= 0; i--) bits.push((val >> i) & 1); };
  pushBits(0b0100, 4); // Byte mode
  pushBits(bytes.length, ver < 10 ? 8 : 16);
  for (const b of bytes) pushBits(b, 8);
  const maxBits = totalDataCw * 8;
  for (let i = 0; i < 4 && bits.length < maxBits; i++) bits.push(0);
  while (bits.length % 8 !== 0) bits.push(0);
  const padBytes = [0xec, 0x11];
  let pi = 0;
  while (bits.length < maxBits) { pushBits(padBytes[pi % 2], 8); pi++; }

  const dataCws = [];
  for (let i = 0; i < bits.length; i += 8) {
    let v = 0;
    for (let j = 0; j < 8; j++) v = (v << 1) | bits[i + j];
    dataCws.push(v);
  }

  const dataBlocks = [], ecBlocks = [];
  let offset = 0;
  for (const [cnt, dcw] of specs) {
    for (let c = 0; c < cnt; c++) {
      const blk = dataCws.slice(offset, offset + dcw);
      offset += dcw;
      dataBlocks.push(blk);
      ecBlocks.push(rsRemainder(blk, ecPerBlk));
    }
  }
  const finalCws = [];
  const maxD = Math.max(...dataBlocks.map(b => b.length));
  for (let i = 0; i < maxD; i++) for (const b of dataBlocks) if (i < b.length) finalCws.push(b[i]);
  for (let i = 0; i < ecPerBlk; i++) for (const b of ecBlocks) finalCws.push(b[i]);

  const N = ver * 4 + 17;
  const mod = Array.from({ length: N }, () => new Int8Array(N).fill(-1));
  const func = Array.from({ length: N }, () => new Uint8Array(N));

  const setFunc = (r, c, v) => { if (r >= 0 && r < N && c >= 0 && c < N) { mod[r][c] = v ? 1 : 0; func[r][c] = 1; } };
  const drawFinder = (r0, c0) => {
    for (let dr = -1; dr <= 7; dr++) {
      for (let dc = -1; dc <= 7; dc++) {
        const r = r0 + dr, c = c0 + dc;
        if (r < 0 || r >= N || c < 0 || c >= N) continue;
        const on = (dr >= 0 && dr <= 6 && dc >= 0 && dc <= 6) &&
          (dr === 0 || dr === 6 || dc === 0 || dc === 6 || (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4));
        setFunc(r, c, on);
      }
    }
  };
  drawFinder(0, 0); drawFinder(0, N - 7); drawFinder(N - 7, 0);

  for (let i = 8; i < N - 8; i++) {
    setFunc(6, i, i % 2 === 0);
    setFunc(i, 6, i % 2 === 0);
  }
  const ap = QR_ALIGN[ver];
  for (const r of ap) for (const c of ap) {
    if ((r <= 8 && c <= 8) || (r <= 8 && c >= N - 8) || (r >= N - 8 && c <= 8)) continue;
    for (let dr = -2; dr <= 2; dr++) for (let dc = -2; dc <= 2; dc++) {
      setFunc(r + dr, c + dc, Math.max(Math.abs(dr), Math.abs(dc)) !== 1);
    }
  }
  setFunc(N - 8, 8, 1); // dark module

  // Reserve format & version areas
  for (let i = 0; i <= 8; i++) {
    if (i !== 6) { setFunc(8, i, 0); setFunc(i, 8, 0); }
    if (i < 8) { setFunc(8, N - 1 - i, 0); }
    if (i < 7) { setFunc(N - 1 - i, 8, 0); }
  }
  if (ver >= 7) {
    const vbits = bchVersion(ver);
    for (let i = 0; i < 18; i++) {
      const bit = (vbits >> i) & 1;
      const r = Math.floor(i / 3), c = N - 11 + (i % 3);
      setFunc(r, c, bit);
      setFunc(c, r, bit);
    }
  }

  // Place data bits
  const allBits = [];
  for (const cw of finalCws) for (let i = 7; i >= 0; i--) allBits.push((cw >> i) & 1);
  let bi = 0, dir = -1;
  for (let col = N - 1; col > 0; col -= 2) {
    if (col === 6) col--;
    for (let i = 0; i < N; i++) {
      const r = dir === -1 ? (N - 1 - i) : i;
      for (let dc = 0; dc < 2; dc++) {
        const c = col - dc;
        if (!func[r][c]) {
          mod[r][c] = bi < allBits.length ? allBits[bi++] : 0;
        }
      }
    }
    dir = -dir;
  }

  // Apply mask 0: (r + c) % 2 === 0 (evaluate all 8 masks for best contrast)
  let bestMask = 0, bestPen = 1e9;
  for (let mask = 0; mask < 8; mask++) {
    const test = mod.map((row, r) => row.map((v, c) => {
      if (func[r][c]) return v;
      let flip = false;
      if (mask === 0) flip = (r + c) % 2 === 0;
      else if (mask === 1) flip = r % 2 === 0;
      else if (mask === 2) flip = c % 3 === 0;
      else if (mask === 3) flip = (r + c) % 3 === 0;
      else if (mask === 4) flip = (Math.floor(r / 2) + Math.floor(c / 3)) % 2 === 0;
      else if (mask === 5) flip = ((r * c) % 2 + (r * c) % 3) === 0;
      else if (mask === 6) flip = (((r * c) % 2 + (r * c) % 3) % 2) === 0;
      else flip = (((r + c) % 2 + (r * c) % 3) % 2) === 0;
      return flip ? (v ^ 1) : v;
    }));
    let pen = 0;
    for (let r = 0; r < N; r++) {
      let run = 1;
      for (let c = 1; c < N; c++) {
        if (test[r][c] === test[r][c - 1]) { run++; if (run === 5) pen += 3; else if (run > 5) pen += 1; }
        else run = 1;
      }
    }
    for (let c = 0; c < N; c++) {
      let run = 1;
      for (let r = 1; r < N; r++) {
        if (test[r][c] === test[r - 1][c]) { run++; if (run === 5) pen += 3; else if (run > 5) pen += 1; }
        else run = 1;
      }
    }
    if (pen < bestPen) { bestPen = pen; bestMask = mask; }
  }

  // Finalize best mask + format info (ECC L = 01)
  for (let r = 0; r < N; r++) {
    for (let c = 0; c < N; c++) {
      if (func[r][c]) continue;
      let flip = false;
      if (bestMask === 0) flip = (r + c) % 2 === 0;
      else if (bestMask === 1) flip = r % 2 === 0;
      else if (bestMask === 2) flip = c % 3 === 0;
      else if (bestMask === 3) flip = (r + c) % 3 === 0;
      else if (bestMask === 4) flip = (Math.floor(r / 2) + Math.floor(c / 3)) % 2 === 0;
      else if (bestMask === 5) flip = ((r * c) % 2 + (r * c) % 3) === 0;
      else if (bestMask === 6) flip = (((r * c) % 2 + (r * c) % 3) % 2) === 0;
      else flip = (((r + c) % 2 + (r * c) % 3) % 2) === 0;
      if (flip) mod[r][c] ^= 1;
    }
  }
  const fmt = bchFormat((0b01 << 3) | bestMask);
  for (let i = 0; i < 15; i++) {
    const bit = (fmt >> (14 - i)) & 1;
    // Copy 1: top-left
    if (i < 6) mod[8][i] = bit;
    else if (i === 6) mod[8][7] = bit;
    else if (i === 7) mod[8][8] = bit;
    else if (i === 8) mod[7][8] = bit;
    else mod[14 - i][8] = bit;

    // Copy 2: bottom-left (0..6) & top-right (7..14)
    if (i < 7) mod[N - 1 - i][8] = bit;
    else mod[8][N - 15 + i] = bit;
  }
  return mod;
}

function renderQrSvg(text, sizePx) {
  const m = makeQrMatrix(text);
  const n = m.length;
  const quiet = 2;
  const total = n + quiet * 2;
  let paths = '';
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      if (m[r][c] === 1) {
        paths += `M${c + quiet},${r + quiet}h1v1h-1z`;
      }
    }
  }
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${sizePx}" height="${sizePx}" viewBox="0 0 ${total} ${total}" shape-rendering="crispEdges"><rect width="${total}" height="${total}" fill="#ffffff"/><path d="${paths}" fill="#000000"/></svg>`;
}
</script>
</body>
</html>
)HTML";

} // namespace pulsekey::ui
