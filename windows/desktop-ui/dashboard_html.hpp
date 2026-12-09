#pragma once

namespace pulsekey::ui {

inline constexpr const char* DASHBOARD_HTML = R"HTML(<!DOCTYPE html>
<html lang="en" data-theme="dark">
<head>
<meta charset="utf-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1"/>
<title>PulseKey — Biometric Laptop Guard</title>
<style>
  :root, [data-theme="dark"] {
    --bg: #0a0a0b;
    --sidebar: #0e0e10;
    --surface: #141416;
    --surface2: #1c1c20;
    --surface3: #252529;
    --border: rgba(255, 255, 255, 0.08);
    --border-strong: rgba(255, 255, 255, 0.14);
    --text: #f5f5f7;
    --muted: #8e8e93;
    --dim: #636366;
    --pri-bg: #f5f5f7;
    --pri-fg: #0a0a0b;
    --sec-bg: #1c1c20;
    --sec-fg: #f5f5f7;
    --orb-grad: linear-gradient(180deg, #e7e2d8 0%, #b9b2a5 100%);
    --orb-fg: #141416;
    --switch-off: #2c2c34;
    --switch-on: #f5f5f7;
    --knob-off: #f5f5f7;
    --knob-on: #0a0a0b;
    --ok: #30d158;
    --warn: #ffd60a;
    --err: #ff453a;
    --shadow: 0 10px 28px rgba(0, 0, 0, 0.45);
  }
  [data-theme="light"] {
    --bg: #f2f2f7;
    --sidebar: #f7f7fa;
    --surface: #ffffff;
    --surface2: #ebebf0;
    --surface3: #e0e0e6;
    --border: rgba(0, 0, 0, 0.07);
    --border-strong: rgba(0, 0, 0, 0.13);
    --text: #111114;
    --muted: #6e6e73;
    --dim: #8e8e93;
    --pri-bg: #111114;
    --pri-fg: #ffffff;
    --sec-bg: #e5e5ea;
    --sec-fg: #111114;
    --orb-grad: linear-gradient(180deg, #2a2a2f 0%, #111114 100%);
    --orb-fg: #f5f5f7;
    --switch-off: #d1d1d6;
    --switch-on: #111114;
    --knob-off: #ffffff;
    --knob-on: #ffffff;
    --ok: #28cd41;
    --warn: #d97706;
    --err: #ff3b30;
    --shadow: 0 8px 24px rgba(0, 0, 0, 0.06);
  }

  * { box-sizing: border-box; }
  html, body { height: 100%; margin: 0; }
  body {
    background: var(--bg);
    color: var(--text);
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", "SF Pro Display", "Segoe UI Variable Text", "Segoe UI", system-ui, sans-serif;
    -webkit-font-smoothing: antialiased;
    line-height: 1.4;
    transition: background .2s ease, color .2s ease;
  }

  .app { display: flex; min-height: 100vh; }

  /* Left Sidebar */
  .sidebar {
    width: 274px;
    flex-shrink: 0;
    background: var(--sidebar);
    border-right: 1px solid var(--border);
    padding: 18px 14px 16px;
    display: flex;
    flex-direction: column;
    gap: 14px;
  }

  .brand-row {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 2px 4px;
  }
  .brand-left { display: flex; align-items: center; gap: 10px; }
  .brand-mark {
    width: 34px;
    height: 34px;
    border-radius: 10px;
    background: #000000;
    border: 1px solid var(--border-strong);
    display: grid;
    place-items: center;
    color: #e7e2d8;
    flex-shrink: 0;
  }
  .brand-name {
    font-size: 19px;
    font-weight: 700;
    letter-spacing: -0.02em;
  }
  .conn-badge {
    display: inline-flex;
    align-items: center;
    padding: 4px 10px;
    border-radius: 999px;
    background: var(--surface2);
    border: 1px solid var(--border);
    font-size: 11.5px;
    font-weight: 600;
    color: var(--text);
  }

  /* Paired Phone Sidebar Widget */
  .phone-card {
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 18px;
    padding: 14px;
    box-shadow: var(--shadow);
  }
  .phone-top { display: flex; align-items: center; gap: 11px; }
  .phone-orb {
    width: 38px;
    height: 38px;
    border-radius: 50%;
    background: var(--orb-grad);
    color: var(--orb-fg);
    display: grid;
    place-items: center;
    flex-shrink: 0;
  }
  .phone-title {
    font-size: 14px;
    font-weight: 650;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .phone-sub { font-size: 11.5px; color: var(--muted); margin-top: 2px; }
  .seg-tags {
    display: grid;
    grid-template-columns: 1fr 1fr;
    margin-top: 12px;
    background: var(--surface2);
    border: 1px solid var(--border);
    border-radius: 10px;
    overflow: hidden;
  }
  .seg-tag {
    padding: 6px 8px;
    font-size: 11px;
    font-weight: 600;
    color: var(--muted);
    text-align: center;
  }
  .seg-tag:first-child { border-right: 1px solid var(--border); }
  .mini-actions {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 7px;
    margin-top: 10px;
  }
  .mini-btn {
    border: 1px solid var(--border);
    background: var(--surface2);
    color: var(--text);
    border-radius: 999px;
    padding: 7px 6px;
    font-size: 11.5px;
    font-weight: 600;
    cursor: pointer;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    transition: background .12s, transform .08s;
  }
  .mini-btn:hover { background: var(--surface3); }
  .mini-btn:active { transform: scale(0.97); }

  /* Sidebar Navigation */
  .nav-list { display: flex; flex-direction: column; gap: 4px; margin-top: 2px; }
  .nav-item {
    width: 100%;
    border: 1px solid transparent;
    background: transparent;
    color: var(--muted);
    border-radius: 12px;
    padding: 10px 12px;
    font-size: 13.5px;
    font-weight: 500;
    cursor: pointer;
    display: flex;
    align-items: center;
    justify-content: space-between;
    transition: background .15s, color .15s, border-color .15s;
    text-align: left;
  }
  .nav-item:hover { background: var(--surface2); color: var(--text); }
  .nav-item.active {
    background: var(--surface2);
    border-color: var(--border-strong);
    color: var(--text);
    font-weight: 600;
  }
  .nav-left { display: flex; align-items: center; gap: 10px; }
  .nav-badge {
    font-size: 11px;
    font-weight: 600;
    padding: 2px 8px;
    border-radius: 999px;
    background: var(--surface3);
    color: var(--text);
  }

  .sidebar-spacer { flex: 1; }

  .appearance-box {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 10px 4px 2px;
    border-top: 1px solid var(--border);
  }
  .appearance-lbl { font-size: 12px; color: var(--muted); font-weight: 500; }
  .seg-pill {
    display: inline-flex;
    background: var(--surface2);
    border: 1px solid var(--border);
    border-radius: 999px;
    padding: 3px;
    gap: 2px;
  }
  .seg-btn {
    border: none;
    background: transparent;
    color: var(--muted);
    font-size: 11.5px;
    font-weight: 600;
    padding: 4px 10px;
    border-radius: 999px;
    cursor: pointer;
    transition: background .15s, color .15s;
  }
  .seg-btn.active {
    background: var(--surface);
    color: var(--text);
    box-shadow: 0 1px 4px rgba(0, 0, 0, 0.25);
  }

  /* Main Area */
  .main { flex: 1; min-width: 0; padding: 26px 28px 40px; overflow-y: auto; }
  .page-head {
    display: flex;
    align-items: flex-start;
    justify-content: space-between;
    gap: 16px;
    margin-bottom: 20px;
    flex-wrap: wrap;
  }
  .page-title { font-size: 26px; font-weight: 700; letter-spacing: -0.02em; margin: 0; }
  .page-sub { font-size: 13px; color: var(--muted); margin-top: 3px; }
  .head-actions { display: flex; gap: 9px; flex-wrap: wrap; }

  button.btn {
    border: none;
    border-radius: 999px;
    padding: 9px 18px;
    font-size: 13px;
    font-weight: 600;
    cursor: pointer;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 7px;
    transition: transform .08s, opacity .15s, background .15s;
  }
  button.btn:active { transform: scale(0.97); }
  button.btn:disabled { opacity: 0.45; cursor: not-allowed; }
  .btn-pri { background: var(--pri-bg); color: var(--pri-fg); }
  .btn-sec { background: var(--sec-bg); color: var(--sec-fg); border: 1px solid var(--border); }
  .btn-danger {
    background: rgba(255, 69, 58, 0.12);
    color: var(--err);
    border: 1px solid rgba(255, 69, 58, 0.28);
  }

  .alert-bar {
    margin-bottom: 18px;
    padding: 13px 16px;
    border-radius: 16px;
    background: var(--surface);
    border: 1px solid var(--border);
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    flex-wrap: wrap;
  }
  .alert-bar.warn { border-color: rgba(255, 214, 10, 0.45); }
  .alert-left { display: flex; align-items: center; gap: 10px; font-size: 13px; }

  /* 4-column Metric Row */
  .metrics {
    display: grid;
    grid-template-columns: repeat(4, minmax(160px, 1fr));
    gap: 14px;
    margin-bottom: 16px;
  }
  .metric-card {
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 18px;
    padding: 14px 16px;
    box-shadow: var(--shadow);
  }
  .metric-top {
    display: flex;
    align-items: center;
    justify-content: space-between;
    font-size: 12px;
    color: var(--muted);
    font-weight: 500;
  }
  .metric-val { font-size: 24px; font-weight: 700; letter-spacing: -0.02em; margin: 6px 0 3px; }
  .metric-sub { font-size: 11.5px; color: var(--muted); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }

  .split-grid {
    display: grid;
    grid-template-columns: 1.25fr 1fr;
    gap: 16px;
    margin-bottom: 16px;
  }
  .card {
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 20px;
    padding: 18px 20px;
    box-shadow: var(--shadow);
  }
  .card-head {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    margin-bottom: 12px;
  }
  .card-title { font-size: 15.5px; font-weight: 650; margin: 0; }

  /* Apple Settings Grouped Rows */
  .toggle-row {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 14px;
    padding: 12px 0;
    border-bottom: 1px solid var(--border);
  }
  .toggle-row:last-of-type { border-bottom: none; }
  .toggle-title { font-size: 13.5px; font-weight: 600; }
  .toggle-sub { font-size: 11.5px; color: var(--muted); margin-top: 2px; }

  .apple-switch { position: relative; display: inline-block; width: 44px; height: 26px; flex-shrink: 0; }
  .apple-switch input { opacity: 0; width: 0; height: 0; }
  .slider {
    position: absolute; inset: 0;
    background: var(--switch-off);
    border-radius: 999px;
    cursor: pointer;
    transition: background .18s ease;
  }
  .slider::before {
    content: "";
    position: absolute;
    height: 20px; width: 20px; left: 3px; top: 3px;
    border-radius: 50%;
    background: var(--knob-off);
    transition: transform .18s ease, background .18s ease;
  }
  .apple-switch input:checked + .slider { background: var(--switch-on); }
  .apple-switch input:checked + .slider::before { transform: translateX(18px); background: var(--knob-on); }

  .kv-row {
    display: flex;
    justify-content: space-between;
    align-items: center;
    padding: 9px 0;
    font-size: 13px;
    border-bottom: 1px solid var(--border);
  }
  .kv-row:last-of-type { border-bottom: none; }
  .kv-k { color: var(--muted); }
  .kv-v { font-weight: 600; text-align: right; max-width: 65%; word-break: break-word; }

  label.fld-lbl { display: block; font-size: 12px; color: var(--muted); font-weight: 600; margin: 10px 0 6px; }
  input[type="text"], input[type="password"] {
    width: 100%;
    padding: 11px 13px;
    border-radius: 12px;
    border: 1px solid var(--border-strong);
    background: var(--surface2);
    color: var(--text);
    font-size: 13.5px;
    outline: none;
    transition: border-color .15s;
  }
  input[type="text"]:focus, input[type="password"]:focus { border-color: var(--text); }

  .hint-box {
    margin-top: 12px;
    padding: 11px 13px;
    border-radius: 12px;
    background: var(--surface2);
    border: 1px solid var(--border);
    font-size: 12px;
    color: var(--muted);
  }

  /* QR Container */
  .qr-panel {
    margin-top: 14px;
    padding: 18px;
    border-radius: 16px;
    background: var(--surface2);
    border: 1px solid var(--border-strong);
    text-align: center;
  }
  .qr-frame {
    display: inline-block;
    background: #ffffff;
    padding: 12px;
    border-radius: 14px;
    box-shadow: 0 8px 24px rgba(0,0,0,0.22);
  }
  .uri-box {
    margin-top: 12px;
    padding: 9px 11px;
    border-radius: 10px;
    background: var(--surface);
    border: 1px solid var(--border);
    font-family: "SF Mono", Consolas, monospace;
    font-size: 11px;
    color: var(--muted);
    word-break: break-all;
    max-height: 68px;
    overflow-y: auto;
    text-align: left;
  }

  /* Dot-Free Clean Grouped Timeline (matches Protection Recent list) */
  .recent-card {
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: 20px;
    overflow: hidden;
    box-shadow: var(--shadow);
  }
  .recent-row {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    padding: 13px 18px;
    border-bottom: 1px solid var(--border);
  }
  .recent-row:last-child { border-bottom: none; }
  .recent-title { font-size: 13.5px; font-weight: 550; }
  .recent-sub { font-size: 12px; color: var(--muted); margin-top: 2px; }
  .recent-time { font-size: 12px; color: var(--muted); white-space: nowrap; font-variant-numeric: tabular-nums; }

  .raw-log {
    margin-top: 12px;
    padding: 14px;
    border-radius: 14px;
    background: var(--surface2);
    border: 1px solid var(--border);
    font-family: "SF Mono", Consolas, monospace;
    font-size: 11.5px;
    color: var(--muted);
    max-height: 300px;
    overflow-y: auto;
    white-space: pre-wrap;
  }

  .msg { margin-top: 10px; font-size: 12.5px; min-height: 18px; color: var(--muted); }
  .msg.ok { color: var(--ok); font-weight: 500; }
  .msg.err { color: var(--err); font-weight: 500; }

  .view { display: none; }
  .view.active { display: block; }

  @media (max-width: 960px) {
    .app { flex-direction: column; }
    .sidebar { width: 100%; border-right: none; border-bottom: 1px solid var(--border); }
    .metrics { grid-template-columns: repeat(2, 1fr); }
    .split-grid { grid-template-columns: 1fr; }
  }
</style>
</head>
<body>
<div class="app">
  <aside class="sidebar">
    <div class="brand-row">
      <div class="brand-left">
        <div class="brand-mark">
          <svg width="22" height="22" viewBox="0 0 32 32" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round">
            <path d="M8 18a8 8 0 0 1 16 0"/>
            <path d="M11 18a5 5 0 0 1 10 0"/>
            <path d="M16 14.5a2 2 0 0 0-1.1 3.7l-.5 3.3h3.2l-.5-3.3A2 2 0 0 0 16 14.5Z"/>
          </svg>
        </div>
        <span class="brand-name">PulseKey</span>
      </div>
      <div class="conn-badge">
        <span id="lblSideConn">Offline</span>
      </div>
    </div>

    <div class="phone-card">
      <div class="phone-top">
        <div class="phone-orb">
          <svg width="17" height="17" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <rect x="6" y="2" width="12" height="20" rx="2.5"/>
            <path d="M10 18h4"/>
          </svg>
        </div>
        <div style="min-width:0">
          <div id="sidePhoneName" class="phone-title">No Phone Paired</div>
          <div id="sidePhoneSub" class="phone-sub">Pair in Link &amp; Setup</div>
        </div>
      </div>
      <div class="seg-tags">
        <span id="lblLan" class="seg-tag">LAN · Ready</span>
        <span id="lblRelay" class="seg-tag">Relay · Off</span>
      </div>
      <div class="mini-actions">
        <button class="mini-btn" onclick="testUnlock()">Test Prompt</button>
        <button class="mini-btn" onclick="switchTab('pair')">Link Setup</button>
      </div>
    </div>

    <nav class="nav-list">
      <button id="navOverview" class="nav-item active" onclick="switchTab('overview')">
        <span class="nav-left">
          <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/>
          </svg>
          Protection
        </span>
      </button>
      <button id="navPair" class="nav-item" onclick="switchTab('pair')">
        <span class="nav-left">
          <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <rect x="3" y="3" width="7" height="7" rx="1"/>
            <rect x="14" y="3" width="7" height="7" rx="1"/>
            <rect x="3" y="14" width="7" height="7" rx="1"/>
            <path d="M14 14h3v3h-3zM20 14v7M14 20h3"/>
          </svg>
          Link &amp; Pairing
        </span>
        <span id="pairNavBadge" class="nav-badge">Setup</span>
      </button>
      <button id="navLogs" class="nav-item" onclick="switchTab('logs')">
        <span class="nav-left">
          <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <path d="M3 12h4l3-9 4 18 3-9h4"/>
          </svg>
          Recent Activity
        </span>
        <span id="logCountBadge" class="nav-badge">0</span>
      </button>
    </nav>

    <div class="sidebar-spacer"></div>

    <div class="appearance-box">
      <span class="appearance-lbl">Appearance</span>
      <div class="seg-pill">
        <button id="btnThemeDark" class="seg-btn active" onclick="setTheme('dark')">Dark</button>
        <button id="btnThemeLight" class="seg-btn" onclick="setTheme('light')">Light</button>
      </div>
    </div>
  </aside>

  <main class="main">
    <div class="page-head">
      <div>
        <h1 id="pageTitle" class="page-title">Protection</h1>
        <div id="pageSub" class="page-sub">Instant lock-screen AirPods-style fingerprint prompt over Direct Wi-Fi &amp; Internet Relay</div>
      </div>
      <div class="head-actions">
        <button class="btn btn-sec" onclick="lockPc()">Lock Laptop</button>
        <button class="btn btn-pri" onclick="testUnlock()">Test Fingerprint Prompt</button>
      </div>
    </div>

    <div id="installBanner" class="alert-bar">
      <div class="alert-left">
        <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
          <path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/>
          <path d="m9 12 2 2 4-4"/>
        </svg>
        <span id="installMsg">Checking Windows Service &amp; Lock Screen Credential Provider...</span>
      </div>
      <div style="display:flex; gap:8px; flex-wrap:wrap">
        <button class="btn btn-sec" style="padding:7px 14px; font-size:12px" onclick="doInstall()">Install / Repair</button>
        <button class="btn btn-danger" style="padding:7px 14px; font-size:12px" onclick="doUninstall()">Uninstall</button>
      </div>
    </div>

    <section id="viewOverview" class="view active">
      <div class="metrics">
        <div class="metric-card">
          <div class="metric-top"><span>CPU Load</span><span>System</span></div>
          <div id="mCpuVal" class="metric-val">—</div>
          <div id="mCpuSub" class="metric-sub">Windows Laptop</div>
        </div>
        <div class="metric-card">
          <div class="metric-top"><span>Memory Used</span><span>RAM</span></div>
          <div id="mRamVal" class="metric-val">—</div>
          <div id="mRamSub" class="metric-sub">Physical Memory</div>
        </div>
        <div class="metric-card">
          <div class="metric-top"><span>Power &amp; Wi-Fi</span><span>Local</span></div>
          <div id="mPowerVal" class="metric-val">—</div>
          <div id="mPowerSub" class="metric-sub">Port 49820</div>
        </div>
        <div class="metric-card">
          <div class="metric-top"><span>Keep-Alive</span><span>13 min</span></div>
          <div id="mRelayVal" class="metric-val" style="font-size:20px; padding-top:3px">Connecting</div>
          <div id="mRelaySub" class="metric-sub">Internet Relay</div>
        </div>
      </div>

      <div class="split-grid">
        <div class="card">
          <div class="card-head">
            <h2 class="card-title">Startup &amp; Triggers</h2>
            <span id="lblService" style="font-size:12px; color:var(--muted)">Checking...</span>
          </div>
          <div class="toggle-row">
            <div>
              <div class="toggle-title">Auto-prompt phone when laptop wakes</div>
              <div class="toggle-sub">Sends challenge the moment lock screen appears</div>
            </div>
            <label class="apple-switch">
              <input id="chkAutoLid" type="checkbox" checked onchange="saveConfig()"/>
              <span class="slider"></span>
            </label>
          </div>
          <div class="toggle-row">
            <div>
              <div class="toggle-title">Show PulseKey on UAC &amp; app prompts</div>
              <div class="toggle-sub">Enables mobile fingerprint approval for elevated prompts</div>
            </div>
            <label class="apple-switch">
              <input id="chkCredUi" type="checkbox" onchange="saveConfig()"/>
              <span class="slider"></span>
            </label>
          </div>
          <div class="hint-box">
            Your Windows password never leaves this laptop. It is encrypted locally and decrypted only when your phone approves Touch ID / Fingerprint.
          </div>
        </div>

        <div class="card">
          <div class="card-head">
            <h2 class="card-title">Internet Relay</h2>
            <span id="lblPhone" style="font-size:12px; color:var(--muted)">Unpaired</span>
          </div>
          <label class="fld-lbl" for="relayUrl">Relay WebSocket URL (4G / 5G fallback)</label>
          <input id="relayUrl" type="text" placeholder="wss://pulsekey-relay.onrender.com"/>
          <div style="display:flex; gap:8px; margin-top:12px">
            <button class="btn btn-pri" style="flex:1" onclick="saveConfig()">Save &amp; Connect</button>
            <button class="btn btn-sec" onclick="switchTab('pair')">QR Pairing</button>
          </div>
          <div id="cfgMsg" class="msg"></div>
          <div class="hint-box">
            Automated <b>/health</b> pings every 13 minutes keep your Render relay awake so unlocks respond instantaneously.
          </div>
        </div>
      </div>

      <div style="display:flex; align-items:center; justify-content:space-between; margin:6px 2px 10px">
        <span style="font-size:16px; font-weight:650">Recent</span>
        <button class="btn btn-sec" style="padding:5px 12px; font-size:12px" onclick="switchTab('logs')">See all</button>
      </div>
      <div id="activityTimeline" class="recent-card">
        <div class="recent-row">
          <div>
            <div class="recent-title">Waiting for events</div>
            <div class="recent-sub">PulseKey listener initializing</div>
          </div>
          <div class="recent-time">Now</div>
        </div>
      </div>
    </section>

    <section id="viewPair" class="view">
      <div class="split-grid">
        <div class="card">
          <div class="card-head">
            <h2 class="card-title">Phone Pairing &amp; Windows Account</h2>
          </div>

          <div id="pairedBox" style="display:none">
            <div class="kv-row"><span class="kv-k">Paired Phone</span><span class="kv-v" id="valPhoneName">—</span></div>
            <div class="kv-row"><span class="kv-k">Phone ID</span><span class="kv-v" id="valPhoneId">—</span></div>
            <div class="kv-row"><span class="kv-k">Windows User</span><span class="kv-v" id="valPairedUser">—</span></div>
            <div class="kv-row"><span class="kv-k">Last Unlock Check</span><span class="kv-v" id="valTestStatus">—</span></div>
            <div style="display:flex; gap:10px; margin-top:14px; flex-wrap:wrap">
              <button class="btn btn-pri" onclick="testUnlock()">Send Test Unlock Popup</button>
              <button class="btn btn-danger" onclick="unpairPhone()">Unpair Phone</button>
            </div>
          </div>

          <div id="pairFormBox">
            <div class="kv-row"><span class="kv-k">Detected Account</span><span class="kv-v" id="valCurrentUser">—</span></div>
            <label class="fld-lbl" for="winPass">Windows Account Password (verified locally)</label>
            <input id="winPass" type="password" placeholder="Enter your Windows sign-in password"/>
            <div style="margin-top:12px">
              <button id="btnStartPair" class="btn btn-pri" style="width:100%" onclick="startPairing()">Verify Password &amp; Generate QR</button>
            </div>
            <div class="hint-box">
              On PulseKey Android, tap <b>+</b> (Add a laptop) and aim your camera at the generated QR code.
            </div>
          </div>

          <div id="qrBox" class="qr-panel" style="display:none">
            <div style="font-size:13px; margin-bottom:10px">Scan in <b>PulseKey Android</b> · expires in <b id="qrTimer">10:00</b></div>
            <div id="qrTarget" class="qr-frame"></div>
            <div class="uri-box" id="qrUriText"></div>
            <div style="margin-top:10px">
              <button class="btn btn-sec" onclick="copyPairUri()">Copy Pairing Link</button>
            </div>
          </div>
          <div id="pairMsg" class="msg"></div>
        </div>

        <div class="card">
          <div class="card-head">
            <h2 class="card-title">Laptop Identity &amp; Endpoints</h2>
          </div>
          <div class="kv-row"><span class="kv-k">PC Name</span><span class="kv-v" id="valPcName">—</span></div>
          <div class="kv-row"><span class="kv-k">PC ID</span><span class="kv-v" id="valPcId">—</span></div>
          <div class="kv-row"><span class="kv-k">LAN Endpoints</span><span class="kv-v" id="valLanIps">—</span></div>
          <div class="kv-row"><span class="kv-k">Windows Service</span><span class="kv-v" id="valSvcState">—</span></div>
          <div class="kv-row"><span class="kv-k">Credential Provider</span><span class="kv-v" id="valCredState">—</span></div>
          <div class="hint-box">
            Both <b>Service</b> and <b>Credential Provider</b> must be Active so PulseKey appears on the Windows Lock Screen.
          </div>
        </div>
      </div>
    </section>

    <section id="viewLogs" class="view">
      <div class="card">
        <div class="card-head">
          <h2 class="card-title">Live Service Diagnostics</h2>
          <button class="btn btn-sec" style="padding:6px 12px; font-size:12px" onclick="refreshStatus()">Refresh</button>
        </div>
        <div id="logBox" class="raw-log">Waiting for status...</div>
      </div>
    </section>
  </main>
</div>

<script>
const TOKEN = new URLSearchParams(location.search).get('token') || '';
let currentUser = null;
let currentPairUri = '';
let qrExpireAt = 0;

function setTheme(theme) {
  const t = (theme === 'light') ? 'light' : 'dark';
  document.documentElement.setAttribute('data-theme', t);
  localStorage.setItem('pk_theme', t);
  document.getElementById('btnThemeDark').classList.toggle('active', t === 'dark');
  document.getElementById('btnThemeLight').classList.toggle('active', t === 'light');
}
setTheme(localStorage.getItem('pk_theme') || 'dark');

function switchTab(tab) {
  const map = {
    overview: { view: 'viewOverview', nav: 'navOverview', title: 'Protection', sub: 'Instant lock-screen AirPods-style fingerprint prompt over Direct Wi-Fi & Internet Relay' },
    pair: { view: 'viewPair', nav: 'navPair', title: 'Link & Pairing', sub: 'Bind your Android fingerprint securely to Windows Hello credentials' },
    logs: { view: 'viewLogs', nav: 'navLogs', title: 'Recent Activity', sub: 'Real-time Wi-Fi, Internet Relay, and Windows lock-screen events' },
  };
  for (const k of Object.keys(map)) {
    document.getElementById(map[k].view).classList.toggle('active', k === tab);
    document.getElementById(map[k].nav).classList.toggle('active', k === tab);
  }
  const cur = map[tab] || map.overview;
  document.getElementById('pageTitle').textContent = cur.title;
  document.getElementById('pageSub').textContent = cur.sub;
}

async function api(path, body = null) {
  const res = await fetch(path + (path.includes('?') ? '&' : '?') + 'token=' + encodeURIComponent(TOKEN), {
    method: body ? 'POST' : 'GET',
    headers: body ? { 'Content-Type': 'application/json', 'X-PulseKey-Token': TOKEN } : { 'X-PulseKey-Token': TOKEN },
    body: body ? JSON.stringify(body) : undefined,
  });
  return res.json();
}

function setText(id, text) {
  const el = document.getElementById(id);
  if (el) el.textContent = text;
}

function showMsg(id, text, isErr) {
  const el = document.getElementById(id);
  if (!el) return;
  el.textContent = text || '';
  el.className = 'msg ' + (text ? (isErr ? 'err' : 'ok') : '');
}

function renderTimeline(logs) {
  const host = document.getElementById('activityTimeline');
  if (!logs || !logs.length) {
    host.innerHTML = '<div class="recent-row"><div><div class="recent-title">No recent events yet</div><div class="recent-sub">Listening on Wi-Fi and Relay</div></div><div class="recent-time">—</div></div>';
    return;
  }
  const recent = logs.slice(-5).reverse();
  host.innerHTML = recent.map(line => {
    const m = line.match(/^\[([^\]]+)\]\s+\[([^\]]+)\]\s+(.*)$/);
    const ts = m ? m[1].slice(11, 16) : '';
    const msg = (m ? m[3] : line).replace(/</g, '&lt;');
    const parts = msg.split(': ');
    const title = parts[0];
    const sub = parts.length > 1 ? parts.slice(1).join(': ') : 'PulseKey Service';
    return `<div class="recent-row"><div><div class="recent-title">${title}</div><div class="recent-sub">${sub}</div></div><div class="recent-time">${ts}</div></div>`;
  }).join('');
}

let cfgLoadedOnce = false;
async function refreshStatus() {
  try {
    const s = await api('/api/status');
    const svcOk = !!s.serviceRunning;
    const credOk = !!s.credProviderRegistered;
    const banner = document.getElementById('installBanner');
    if (svcOk && credOk) {
      banner.className = 'alert-bar';
      setText('installMsg', 'Windows Service & Lock Screen Credential Provider are active.');
    } else {
      banner.className = 'alert-bar warn';
      setText('installMsg',
        'Setup incomplete: ' + (!svcOk ? 'Service not running. ' : '') + (!credOk ? 'Lock screen provider not registered.' : ''));
    }

    setText('lblService', svcOk ? 'Service: Active' : 'Service: Stopped');
    setText('lblLan', s.lanClients > 0 ? 'Wi-Fi · Direct' : ('Port ' + (s.lanPort || 49820)));
    setText('lblRelay', s.relayConnected ? 'Relay · On' : (s.relayUrl ? 'Relay · Retry' : 'Relay · Off'));
    const phoneOnline = (s.lanClients > 0) || !!s.relayPeerOnline;
    setText('lblPhone', !s.paired ? 'Unpaired' : (phoneOnline ? 'Online' : 'Standby'));
    setText('lblSideConn', s.lanClients > 0 ? 'Wi-Fi' : (s.relayConnected ? 'Relay' : 'Offline'));

    setText('sidePhoneName', s.paired ? (s.phoneName || 'Android Phone') : 'No Phone Paired');
    setText('sidePhoneSub', !s.paired
      ? 'Pair in Link & Setup'
      : (s.lanClients > 0 ? 'Direct Wi-Fi · Connected' : (s.relayPeerOnline ? 'Internet Relay · Online' : 'Standby · Listening')));
    setText('pairNavBadge', s.paired ? 'Linked' : 'Setup');

    currentUser = s.currentUser || null;
    const userDisp = currentUser
      ? ((currentUser.domain ? currentUser.domain + '\\' : '') + currentUser.username)
      : 'Unknown';
    setText('valCurrentUser', userDisp);
    setText('valPcName', s.pcName || '—');
    setText('valPcId', s.pcId || '—');
    setText('valLanIps', (s.lanIps || []).map(ip => ip + ':' + (s.lanPort || 49820)).join(', ') || 'No Wi-Fi/LAN IP');
    setText('valSvcState', svcOk ? 'Running' : 'Stopped');
    setText('valCredState', credOk ? 'Registered' : 'Not Registered');

    setText('mCpuVal', (typeof s.cpuPct === 'number') ? (s.cpuPct + '%') : 'Active');
    setText('mCpuSub', (s.pcName || 'Laptop') + ' (' + (currentUser ? currentUser.username : 'User') + ')');
    setText('mRamVal', s.ramUsedLabel || '—');
    setText('mRamSub', s.ramTotalLabel || 'Physical RAM');
    setText('mPowerVal', (typeof s.batteryPct === 'number') ? (s.batteryPct + '%') : (s.acOnline ? 'AC' : 'Ready'));
    setText('mPowerSub', (s.lanClients > 0)
      ? (s.lanClients + ' device via Wi-Fi')
      : ((s.lanIps && s.lanIps[0]) ? s.lanIps[0] : 'Direct Wi-Fi'));
    setText('mRelayVal', s.relayConnected ? 'Online Ready' : (s.relayUrl ? 'Connecting' : 'Not Set'));
    setText('mRelaySub', s.relayUrl || 'Add Relay URL');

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
      setText('valPhoneName', s.phoneName || 'Android Phone');
      setText('valPhoneId', s.phoneId || '—');
      setText('valPairedUser', s.pairedUser || '—');
      setText('valTestStatus', s.lastTestResult || 'Ready');
    } else {
      pairedBox.style.display = 'none';
      pairFormBox.style.display = 'block';
    }

    const logCount = (s.logs && s.logs.length) ? s.logs.length : 0;
    setText('logCountBadge', String(logCount));
    renderTimeline(s.logs || []);
    if (logCount) {
      setText('logBox', s.logs.join('\n'));
    } else if (!svcOk) {
      setText('logBox', 'Install and start the Windows Service to view live events.');
    }
  } catch (e) {
    setText('lblService', 'Disconnected');
    setText('lblSideConn', 'Offline');
    document.getElementById('installBanner').className = 'alert-bar warn';
    setText('installMsg', 'Lost connection to PulseKeyManager tray app. Reopen PulseKeyManager.exe.');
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
    showMsg('cfgMsg', r.ok ? 'Settings saved and applied.' : (r.error || 'Failed to save config'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('cfgMsg', 'Connection lost to PulseKeyManager: reopen dashboard.', true);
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
  showMsg('pairMsg', 'Verifying Windows password & starting pairing session (approve UAC if prompted)...', false);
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
    showMsg('pairMsg', 'QR Code ready! Scan with your PulseKey Android app.', false);
  } catch (e) {
    showMsg('pairMsg', 'Dashboard disconnected from PulseKeyManager.exe. Reopen PulseKeyManager.', true);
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
    showMsg('pairMsg', 'QR code expired. Generate a new QR code to pair.', true);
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
    showMsg('pairMsg', r.ok ? 'Popup sent! Check your phone for the AirPods-style fingerprint sheet.' : (r.error || 'Test failed'), !r.ok);
    showMsg('cfgMsg', r.ok ? 'Prompt sent to your phone!' : (r.error || 'Pair phone first'), !r.ok);
    refreshStatus();
  } catch (e) {
    showMsg('cfgMsg', 'Connection lost: reopen PulseKeyManager.', true);
  }
}

async function lockPc() {
  try {
    await api('/api/lock-pc', {});
  } catch (e) {}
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
  pushBits(0b0100, 4);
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
  setFunc(N - 8, 8, 1);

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
    if (i < 6) mod[8][i] = bit;
    else if (i === 6) mod[8][7] = bit;
    else if (i === 7) mod[8][8] = bit;
    else if (i === 8) mod[7][8] = bit;
    else mod[14 - i][8] = bit;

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
