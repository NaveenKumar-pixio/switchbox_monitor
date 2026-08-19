/*********
  IoT Switch Box Monitoring - Prototype with 16x2 I2C LCD
  ESP8266 + DHT11 + MQ-2 + DC Voltage + Buzzer + Relay + I2C LCD
  Features: Real-time dashboard, relay control, alarm system
*********/

#include <ESP8266WiFi.h>
#include <ESPAsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <DHT.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ─── WiFi Credentials ───────────────────────────────────────────────────────
const char* ssid     = "EB";
const char* password = "12345678";

// ─── Pin Definitions ─────────────────────────────────────────────────────────
#define DHTPIN      D4
#define DHTTYPE     DHT11
#define SMOKE_PIN   D3    // GPIO0 — MQ-2 digital output (LOW = smoke)
#define VOLT_PIN    A0    // Voltage divider input
#define BUZZER_PIN  D0
#define FAN_RELAY   D6    // Relay IN1
#define MOTOR_RELAY D7    // Relay IN2

// ─── Objects ─────────────────────────────────────────────────────────────────
LiquidCrystal_I2C lcd(0x27, 16, 2); // Try 0x3F if blank screen
DHT dht(DHTPIN, DHTTYPE);
AsyncWebServer server(80);

// ─── Sensor Data ─────────────────────────────────────────────────────────────
float temperature   = 0.0;
float humidity      = 0.0;
bool  smokeDetected = false;
float dcVoltage     = 0.0;

// ─── Control State ───────────────────────────────────────────────────────────
bool motorManualState  = false;
bool fanManualOverride = false; // true = forced ON regardless of auto logic
bool fanTempEnable     = true;  // true = fan auto-ON when temp >= fanTempThreshold

// ─── Thresholds ──────────────────────────────────────────────────────────────
const float HIGH_VOLT_THRESHOLD = 14.0;
const float HIGH_TEMP_THRESHOLD = 40.0;  // Alarm threshold
float       fanTempThreshold    = 35.0;  // Fan kicks on at this temp (adjustable via UI)

// ─── Timing ──────────────────────────────────────────────────────────────────
unsigned long previousMillis = 0;
const long    sensorInterval  = 2000;

// ─── HTML Page ───────────────────────────────────────────────────────────────
const char HTML_PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>ZeroFlame Monitor</title>
<link rel="preconnect" href="https://fonts.googleapis.com">
<link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
<link href="https://fonts.googleapis.com/css2?family=Share+Tech+Mono&family=Barlow+Condensed:wght@300;400;600;700;900&display=swap" rel="stylesheet">
<style>
  :root {
    --bg:       #090c0f;
    --panel:    #0e1318;
    --border:   #1c2730;
    --accent:   #00e5ff;
    --accent2:  #ff6b00;
    --ok:       #00ff88;
    --warn:     #ffcc00;
    --danger:   #ff2244;
    --text:     #c8d8e8;
    --muted:    #4a6070;
    --mono:     'Share Tech Mono', monospace;
    --display:  'Barlow Condensed', sans-serif;
  }

  *, *::before, *::after { box-sizing: border-box; margin: 0; padding: 0; }

  body {
    background: var(--bg);
    color: var(--text);
    font-family: var(--display);
    min-height: 100vh;
    overflow-x: hidden;
  }

  /* Grid background */
  body::before {
    content: '';
    position: fixed;
    inset: 0;
    background-image:
      linear-gradient(rgba(0,229,255,0.025) 1px, transparent 1px),
      linear-gradient(90deg, rgba(0,229,255,0.025) 1px, transparent 1px);
    background-size: 40px 40px;
    pointer-events: none;
    z-index: 0;
  }

  .container {
    position: relative;
    z-index: 1;
    max-width: 900px;
    margin: 0 auto;
    padding: 24px 16px 48px;
  }

  /* ── Header ── */
  header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    border-bottom: 1px solid var(--border);
    padding-bottom: 16px;
    margin-bottom: 28px;
    flex-wrap: wrap;
    gap: 12px;
  }

  .logo-group { display: flex; flex-direction: column; gap: 2px; }

  .logo-label {
    font-size: 11px;
    font-weight: 300;
    letter-spacing: 4px;
    color: var(--muted);
    text-transform: uppercase;
    font-family: var(--mono);
  }

  .logo-title {
    font-size: 32px;
    font-weight: 900;
    letter-spacing: 2px;
    text-transform: uppercase;
    line-height: 1;
    color: #fff;
  }

  .logo-title span { color: var(--accent); }

  .status-pill {
    display: flex;
    align-items: center;
    gap: 8px;
    background: var(--panel);
    border: 1px solid var(--border);
    padding: 8px 16px;
    font-family: var(--mono);
    font-size: 12px;
    letter-spacing: 1px;
    color: var(--muted);
  }

  .status-pill .dot {
    width: 8px; height: 8px;
    border-radius: 50%;
    background: var(--ok);
    box-shadow: 0 0 8px var(--ok);
    animation: pulse 2s ease-in-out infinite;
  }

  @keyframes pulse {
    0%, 100% { opacity: 1; }
    50% { opacity: 0.4; }
  }

  /* ── Alarm Banner ── */
  #alarmBanner {
    display: none;
    align-items: center;
    gap: 12px;
    background: rgba(255,34,68,0.12);
    border: 1px solid var(--danger);
    padding: 12px 20px;
    margin-bottom: 24px;
    animation: flashBorder 0.8s linear infinite alternate;
  }

  #alarmBanner.show { display: flex; }

  @keyframes flashBorder {
    from { border-color: var(--danger); }
    to   { border-color: rgba(255,34,68,0.2); }
  }

  .alarm-icon {
    font-size: 22px;
    animation: flashBorder 0.6s linear infinite alternate;
  }

  .alarm-text {
    font-size: 16px;
    font-weight: 700;
    letter-spacing: 2px;
    text-transform: uppercase;
    color: var(--danger);
  }

  .alarm-sub {
    font-family: var(--mono);
    font-size: 11px;
    color: rgba(255,34,68,0.7);
    margin-top: 2px;
  }

  /* ── Section Title ── */
  .section-title {
    font-size: 11px;
    font-weight: 600;
    letter-spacing: 4px;
    text-transform: uppercase;
    color: var(--muted);
    margin-bottom: 14px;
    display: flex;
    align-items: center;
    gap: 10px;
  }

  .section-title::after {
    content: '';
    flex: 1;
    height: 1px;
    background: var(--border);
  }

  /* ── Sensor Cards Grid ── */
  .cards-grid {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(190px, 1fr));
    gap: 12px;
    margin-bottom: 28px;
  }

  .card {
    background: var(--panel);
    border: 1px solid var(--border);
    padding: 20px;
    position: relative;
    overflow: hidden;
    transition: border-color 0.3s;
  }

  .card::before {
    content: '';
    position: absolute;
    top: 0; left: 0;
    width: 3px; height: 100%;
    background: var(--accent);
    transition: background 0.3s;
  }

  .card.warn::before  { background: var(--warn); }
  .card.alarm::before { background: var(--danger); }
  .card.ok::before    { background: var(--ok); }

  .card-label {
    font-size: 11px;
    font-weight: 600;
    letter-spacing: 3px;
    text-transform: uppercase;
    color: var(--muted);
    margin-bottom: 10px;
  }

  .card-value {
    font-family: var(--mono);
    font-size: 38px;
    font-weight: 400;
    line-height: 1;
    color: #fff;
    transition: color 0.3s;
  }

  .card-value .unit {
    font-size: 16px;
    color: var(--muted);
    margin-left: 4px;
  }

  .card-sub {
    margin-top: 10px;
    font-size: 11px;
    font-family: var(--mono);
    color: var(--muted);
  }

  .card-badge {
    display: inline-block;
    margin-top: 10px;
    padding: 3px 10px;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 2px;
    text-transform: uppercase;
    background: rgba(0,255,136,0.1);
    color: var(--ok);
    border: 1px solid rgba(0,255,136,0.3);
  }

  .card-badge.warn  { background: rgba(255,204,0,0.1);  color: var(--warn);   border-color: rgba(255,204,0,0.3); }
  .card-badge.alarm { background: rgba(255,34,68,0.1);  color: var(--danger); border-color: rgba(255,34,68,0.3); }

  /* ── Bar Indicator ── */
  .bar-track {
    margin-top: 12px;
    height: 3px;
    background: var(--border);
    position: relative;
    overflow: visible;
  }

  .bar-fill {
    height: 100%;
    background: var(--accent);
    transition: width 0.6s cubic-bezier(0.4,0,0.2,1), background 0.3s;
    position: relative;
  }

  .bar-fill::after {
    content: '';
    position: absolute;
    right: -1px; top: -4px;
    width: 3px; height: 11px;
    background: inherit;
    box-shadow: 0 0 8px currentColor;
  }

  /* ── Relay Controls ── */
  .controls-row {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 12px;
    margin-bottom: 28px;
  }

  .relay-card {
    background: var(--panel);
    border: 1px solid var(--border);
    padding: 20px;
  }

  .relay-header {
    display: flex;
    align-items: flex-start;
    justify-content: space-between;
    margin-bottom: 14px;
  }

  .relay-name {
    font-size: 13px;
    font-weight: 700;
    letter-spacing: 2px;
    text-transform: uppercase;
  }

  .relay-desc {
    font-size: 11px;
    color: var(--muted);
    font-family: var(--mono);
    margin-top: 3px;
  }

  .relay-state {
    font-family: var(--mono);
    font-size: 10px;
    letter-spacing: 1px;
    padding: 3px 8px;
    border: 1px solid var(--border);
    color: var(--muted);
    text-transform: uppercase;
    transition: all 0.3s;
    white-space: nowrap;
  }

  .relay-state.active {
    color: var(--ok);
    border-color: rgba(0,255,136,0.4);
    background: rgba(0,255,136,0.07);
    box-shadow: 0 0 12px rgba(0,255,136,0.15);
  }

  /* Toggle Switch */
  .toggle-row {
    display: flex;
    align-items: center;
    justify-content: space-between;
  }

  .toggle-label { font-size: 12px; color: var(--muted); letter-spacing: 1px; }

  .toggle {
    position: relative;
    width: 48px;
    height: 24px;
  }

  .toggle input { opacity: 0; width: 0; height: 0; }

  .slider {
    position: absolute;
    inset: 0;
    cursor: pointer;
    background: var(--border);
    transition: 0.3s;
    border: 1px solid var(--muted);
  }

  .slider::before {
    content: '';
    position: absolute;
    height: 16px; width: 16px;
    left: 3px; top: 3px;
    background: var(--muted);
    transition: 0.3s;
  }

  input:checked + .slider { background: rgba(0,229,255,0.2); border-color: var(--accent); }
  input:checked + .slider::before { transform: translateX(24px); background: var(--accent); box-shadow: 0 0 8px var(--accent); }

  /* ── Settings Panel ── */
  .settings-panel {
    background: var(--panel);
    border: 1px solid var(--border);
    padding: 20px;
    margin-bottom: 28px;
  }

  .settings-row {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex-wrap: wrap;
    gap: 16px;
  }

  .setting-item {
    display: flex;
    align-items: center;
    gap: 14px;
  }

  .setting-label {
    font-size: 12px;
    font-weight: 600;
    letter-spacing: 2px;
    text-transform: uppercase;
    color: var(--text);
  }

  .setting-desc {
    font-family: var(--mono);
    font-size: 10px;
    color: var(--muted);
    margin-top: 2px;
  }

  .threshold-input-wrap {
    display: flex;
    align-items: center;
    gap: 8px;
    background: var(--bg);
    border: 1px solid var(--border);
    padding: 6px 12px;
    transition: border-color 0.2s;
  }

  .threshold-input-wrap:focus-within { border-color: var(--accent); }

  .threshold-input {
    background: transparent;
    border: none;
    outline: none;
    color: var(--accent);
    font-family: var(--mono);
    font-size: 20px;
    width: 52px;
    text-align: center;
  }

  .threshold-unit {
    font-family: var(--mono);
    font-size: 13px;
    color: var(--muted);
  }

  .threshold-btns {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }

  .threshold-btn {
    background: var(--border);
    border: none;
    color: var(--text);
    cursor: pointer;
    width: 22px; height: 18px;
    font-size: 10px;
    display: flex;
    align-items: center;
    justify-content: center;
    transition: background 0.15s;
    font-family: var(--mono);
  }

  .threshold-btn:hover { background: var(--accent); color: var(--bg); }

  .apply-btn {
    background: transparent;
    border: 1px solid var(--accent);
    color: var(--accent);
    font-family: var(--mono);
    font-size: 11px;
    letter-spacing: 2px;
    padding: 8px 18px;
    cursor: pointer;
    text-transform: uppercase;
    transition: all 0.2s;
  }

  .apply-btn:hover { background: var(--accent); color: var(--bg); }

  .fan-trigger-tag {
    display: none;
    font-family: var(--mono);
    font-size: 10px;
    letter-spacing: 1px;
    padding: 3px 10px;
    background: rgba(255,107,0,0.12);
    border: 1px solid rgba(255,107,0,0.4);
    color: var(--accent2);
    text-transform: uppercase;
    margin-top: 8px;
  }

  .fan-trigger-tag.show { display: inline-block; }
  footer {
    border-top: 1px solid var(--border);
    padding-top: 16px;
    margin-top: 12px;
    display: flex;
    justify-content: space-between;
    align-items: center;
    flex-wrap: wrap;
    gap: 8px;
  }

  .footer-mono {
    font-family: var(--mono);
    font-size: 11px;
    color: var(--muted);
    letter-spacing: 1px;
  }

  #lastUpdate { color: var(--accent); }

  /* ── Responsive ── */
  @media (max-width: 520px) {
    .controls-row { grid-template-columns: 1fr; }
    .logo-title { font-size: 24px; }
    .card-value { font-size: 30px; }
  }
</style>
</head>
<body>
<div class="container">

  <!-- Header -->
  <header>
    <div class="logo-group">
      <span class="logo-label">Industrial IoT</span>
      <span class="logo-title">Zero<span>Flame</span> Monitor</span>
    </div>
    <div class="status-pill">
      <span class="dot"></span>
      <span>LIVE</span>
    </div>
  </header>

  <!-- Alarm Banner -->
  <div id="alarmBanner">
    <span class="alarm-icon">⚠</span>
    <div>
      <div class="alarm-text" id="alarmText">ALARM ACTIVE</div>
      <div class="alarm-sub" id="alarmSub">Check sensor readings below</div>
    </div>
  </div>

  <!-- Sensor Readings -->
  <div class="section-title">Sensor Readings</div>

  <div class="cards-grid">

    <!-- Temperature -->
    <div class="card" id="cardTemp">
      <div class="card-label">Temperature</div>
      <div class="card-value"><span id="tempVal">--</span><span class="unit">°C</span></div>
      <div class="bar-track"><div class="bar-fill" id="barTemp" style="width:0%"></div></div>
      <div class="card-sub" id="subTemp">Reading...</div>
    </div>

    <!-- Humidity -->
    <div class="card" id="cardHum">
      <div class="card-label">Humidity</div>
      <div class="card-value"><span id="humVal">--</span><span class="unit">%</span></div>
      <div class="bar-track"><div class="bar-fill" id="barHum" style="width:0%;background:var(--accent2)"></div></div>
      <div class="card-sub" id="subHum">Reading...</div>
    </div>

    <!-- DC Voltage -->
    <div class="card" id="cardVolt">
      <div class="card-label">DC Voltage</div>
      <div class="card-value"><span id="voltVal">--</span><span class="unit">V</span></div>
      <div class="bar-track"><div class="bar-fill" id="barVolt" style="width:0%;background:var(--warn)"></div></div>
      <div class="card-sub" id="subVolt">Reading...</div>
    </div>

    <!-- Smoke -->
    <div class="card" id="cardSmoke">
      <div class="card-label">Gas / Smoke</div>
      <div class="card-value" id="smokeVal" style="font-size:28px">--</div>
      <div class="card-badge" id="smokeBadge">CLEAR</div>
      <div class="card-sub" style="margin-top:6px">MQ-2 Sensor</div>
    </div>

  </div>

  <!-- Fan Temperature Control -->
  <div class="section-title">Fan Auto-Temperature Control</div>

  <div class="settings-panel" style="margin-bottom:28px">
    <div class="settings-row">

      <div class="setting-item">
        <div>
          <div class="setting-label">Temp-Based Fan (IN1)</div>
          <div class="setting-desc">Auto-ON when temperature exceeds threshold</div>
        </div>
        <label class="toggle">
          <input type="checkbox" id="fanTempToggle" checked onchange="setFanTempEnable(this.checked)">
          <span class="slider"></span>
        </label>
      </div>

      <div class="setting-item">
        <div>
          <div class="setting-label">Trigger Threshold</div>
          <div class="setting-desc">Fan turns ON above this temperature</div>
        </div>
        <div style="display:flex;align-items:center;gap:8px">
          <div class="threshold-input-wrap">
            <input class="threshold-input" type="number" id="fanTempThreshInput" value="35" min="20" max="60" step="1">
            <span class="threshold-unit">°C</span>
            <div class="threshold-btns">
              <button class="threshold-btn" onclick="stepThresh(1)">▲</button>
              <button class="threshold-btn" onclick="stepThresh(-1)">▼</button>
            </div>
          </div>
          <button class="apply-btn" onclick="applyThreshold()">APPLY</button>
        </div>
      </div>

    </div>

    <div style="margin-top:14px;display:flex;align-items:center;gap:12px;flex-wrap:wrap">
      <span style="font-family:var(--mono);font-size:11px;color:var(--muted)">FAN TRIGGER REASON:</span>
      <span id="tagSmoke"   class="fan-trigger-tag">SMOKE</span>
      <span id="tagTemp"    class="fan-trigger-tag">TEMP HIGH</span>
      <span id="tagManual"  class="fan-trigger-tag">MANUAL</span>
      <span id="tagNone"    style="font-family:var(--mono);font-size:11px;color:var(--muted)">NONE — FAN OFF</span>
    </div>
  </div>

  <!-- Relay Controls -->
  <div class="section-title">Relay Controls</div>

  <div class="controls-row">

    <!-- Fan Relay -->
    <div class="relay-card">
      <div class="relay-header">
        <div>
          <div class="relay-name">Fan / Exhaust</div>
          <div class="relay-desc">Auto: ON when smoke detected</div>
        </div>
        <span class="relay-state" id="fanState">OFF</span>
      </div>
      <div class="toggle-row">
        <span class="toggle-label">MANUAL OVERRIDE</span>
        <label class="toggle">
          <input type="checkbox" id="fanToggle" onchange="setRelay('fan', this.checked)">
          <span class="slider"></span>
        </label>
      </div>
    </div>

    <!-- Motor Relay -->
    <div class="relay-card">
      <div class="relay-header">
        <div>
          <div class="relay-name">Motor</div>
          <div class="relay-desc">Blocked during alarm conditions</div>
        </div>
        <span class="relay-state" id="motorState">OFF</span>
      </div>
      <div class="toggle-row">
        <span class="toggle-label">ENABLE MOTOR</span>
        <label class="toggle">
          <input type="checkbox" id="motorToggle" onchange="setRelay('motor', this.checked)">
          <span class="slider"></span>
        </label>
      </div>
    </div>

  </div>

  <!-- Footer -->
  <footer>
    <span class="footer-mono">ESP8266 · DHT11 · MQ-2 · 12V DC</span>
    <span class="footer-mono">LAST UPDATE: <span id="lastUpdate">--:--:--</span></span>
  </footer>

</div>

<script>
const HIGH_VOLT = 14.0;
const HIGH_TEMP = 45.0;

async function fetchData() {
  try {
    const res = await fetch('/data');
    const d = await res.json();
    update(d);
  } catch(e) { console.warn('Fetch error', e); }
}

function update(d) {
  // ── Temperature ──
  const t = parseFloat(d.temperature);
  document.getElementById('tempVal').textContent = t.toFixed(1);
  const tPct = Math.min(100, (t / 80) * 100);
  const barT = document.getElementById('barTemp');
  barT.style.width = tPct + '%';
  const cardT = document.getElementById('cardTemp');
  if (t >= HIGH_TEMP) {
    barT.style.background = 'var(--danger)';
    cardT.className = 'card alarm';
    document.getElementById('subTemp').textContent = '⚠ HIGH TEMP';
  } else if (t >= parseFloat(document.getElementById('fanTempThreshInput').value)) {
    barT.style.background = 'var(--accent2)';
    cardT.className = 'card warn';
    document.getElementById('subTemp').textContent = '🌀 FAN TRIGGER';
  } else if (t >= 35) {
    barT.style.background = 'var(--warn)';
    cardT.className = 'card warn';
    document.getElementById('subTemp').textContent = 'Elevated';
  } else {
    barT.style.background = 'var(--ok)';
    cardT.className = 'card ok';
    document.getElementById('subTemp').textContent = 'Normal';
  }

  // ── Humidity ──
  const h = parseFloat(d.humidity);
  document.getElementById('humVal').textContent = h.toFixed(0);
  document.getElementById('barHum').style.width = Math.min(100, h) + '%';
  document.getElementById('subHum').textContent = h > 80 ? 'High Humidity' : h < 30 ? 'Low Humidity' : 'Normal';

  // ── Voltage ──
  const v = parseFloat(d.voltage);
  document.getElementById('voltVal').textContent = v.toFixed(1);
  const vPct = Math.min(100, (v / 20) * 100);
  const barV = document.getElementById('barVolt');
  barV.style.width = vPct + '%';
  const cardV = document.getElementById('cardVolt');
  if (v > HIGH_VOLT) {
    barV.style.background = 'var(--danger)';
    cardV.className = 'card alarm';
    document.getElementById('subVolt').textContent = '⚠ OVERVOLTAGE';
  } else if (v > 13) {
    barV.style.background = 'var(--warn)';
    cardV.className = 'card warn';
    document.getElementById('subVolt').textContent = 'Near threshold';
  } else {
    barV.style.background = 'var(--ok)';
    cardV.className = 'card ok';
    document.getElementById('subVolt').textContent = 'Normal range';
  }

  // ── Smoke ──
  const smoke = d.smoke === 'true' || d.smoke === true;
  const cardS = document.getElementById('cardSmoke');
  const badge = document.getElementById('smokeBadge');
  const smokeVal = document.getElementById('smokeVal');
  if (smoke) {
    smokeVal.textContent = 'SMOKE';
    smokeVal.style.color = 'var(--danger)';
    cardS.className = 'card alarm';
    badge.className = 'card-badge alarm';
    badge.textContent = '⚠ DETECTED';
  } else {
    smokeVal.textContent = 'CLEAR';
    smokeVal.style.color = 'var(--ok)';
    cardS.className = 'card ok';
    badge.className = 'card-badge';
    badge.textContent = 'NO GAS';
  }

  // ── Fan trigger reason tags ──
  const fanManual   = d.fanManual === 'true' || d.fanManual === true;
  const fanTempTrig = d.fanTempTriggered === 'true' || d.fanTempTriggered === true;
  const fanOn       = d.fan === 'true' || d.fan === true;

  document.getElementById('tagSmoke').className  = 'fan-trigger-tag' + (smoke     ? ' show' : '');
  document.getElementById('tagTemp').className   = 'fan-trigger-tag' + (fanTempTrig ? ' show' : '');
  document.getElementById('tagManual').className = 'fan-trigger-tag' + (fanManual  ? ' show' : '');
  document.getElementById('tagNone').style.display = (!smoke && !fanTempTrig && !fanManual) ? '' : 'none';

  // Sync fanTempEnable toggle
  const fte = document.getElementById('fanTempToggle');
  const fanTempEnabled = d.fanTempEnable === 'true' || d.fanTempEnable === true;
  if (fte.checked !== fanTempEnabled) fte.checked = fanTempEnabled;

  // Sync threshold input (only if user not focused on it)
  const threshInput = document.getElementById('fanTempThreshInput');
  if (document.activeElement !== threshInput) {
    threshInput.value = parseFloat(d.fanTempThreshold).toFixed(0);
  }

  // ── Relay States ──
  const motorOn = d.motor === 'true' || d.motor === true;

  const fanState = document.getElementById('fanState');
  fanState.textContent = fanOn ? 'RUNNING' : 'OFF';
  fanState.className = 'relay-state' + (fanOn ? ' active' : '');

  const motorState = document.getElementById('motorState');
  motorState.textContent = motorOn ? 'RUNNING' : 'OFF';
  motorState.className = 'relay-state' + (motorOn ? ' active' : '');

  // Sync toggles
  const ft = document.getElementById('fanToggle');
  const mt = document.getElementById('motorToggle');
  if (ft.checked !== fanManual) ft.checked = fanManual;
  const motorManual = d.motorManual === 'true' || d.motorManual === true;
  if (mt.checked !== motorManual) mt.checked = motorManual;

  // ── Alarm Banner ──
  const alarm = smoke || v > HIGH_VOLT || t >= HIGH_TEMP;
  const banner = document.getElementById('alarmBanner');
  const alarmText = document.getElementById('alarmText');
  const alarmSub = document.getElementById('alarmSub');
  if (alarm) {
    banner.classList.add('show');
    const reasons = [];
    if (smoke) reasons.push('SMOKE/GAS');
    if (v > HIGH_VOLT) reasons.push('OVERVOLTAGE');
    if (t >= HIGH_TEMP) reasons.push('HIGH TEMP');
    alarmText.textContent = reasons.join(' · ') + ' — ALARM ACTIVE';
    alarmSub.textContent = 'Motor disabled. Check ZeroFlame immediately.';
  } else {
    banner.classList.remove('show');
  }

  // ── Timestamp ──
  const now = new Date();
  document.getElementById('lastUpdate').textContent = now.toTimeString().slice(0, 8);
}

async function setRelay(type, state) {
  try { await fetch(`/relay?type=${type}&state=${state ? 1 : 0}`); }
  catch(e) { console.warn('Relay error', e); }
}

async function setFanTempEnable(state) {
  try { await fetch(`/settings?fanTempEnable=${state ? 1 : 0}`); }
  catch(e) { console.warn('Settings error', e); }
}

function stepThresh(delta) {
  const inp = document.getElementById('fanTempThreshInput');
  let val = parseInt(inp.value) + delta;
  val = Math.max(20, Math.min(60, val));
  inp.value = val;
}

async function applyThreshold() {
  const val = document.getElementById('fanTempThreshInput').value;
  try { await fetch(`/settings?fanTempThreshold=${val}`); }
  catch(e) { console.warn('Threshold error', e); }
}

fetchData();
setInterval(fetchData, 2000);
</script>
</body>
</html>
)rawliteral";

// ─── JSON Data Handler ────────────────────────────────────────────────────────
String buildJSON() {
  bool fanTempTriggered = fanTempEnable && (temperature >= fanTempThreshold);
  bool motorActuallyOn  = motorManualState && !smokeDetected && (dcVoltage <= HIGH_VOLT_THRESHOLD);
  bool fanActuallyOn    = smokeDetected || fanManualOverride || fanTempTriggered;

  String json = "{";
  json += "\"temperature\":"     + String(temperature, 1)  + ",";
  json += "\"humidity\":"        + String(humidity, 0)     + ",";
  json += "\"voltage\":"         + String(dcVoltage, 2)    + ",";
  json += "\"smoke\":"           + String(smokeDetected    ? "true" : "false") + ",";
  json += "\"fan\":"             + String(fanActuallyOn    ? "true" : "false") + ",";
  json += "\"fanTempTriggered\":" + String(fanTempTriggered ? "true" : "false") + ",";
  json += "\"motor\":"           + String(motorActuallyOn  ? "true" : "false") + ",";
  json += "\"fanManual\":"       + String(fanManualOverride ? "true" : "false") + ",";
  json += "\"fanTempEnable\":"   + String(fanTempEnable    ? "true" : "false") + ",";
  json += "\"fanTempThreshold\":" + String(fanTempThreshold, 1) + ",";
  json += "\"motorManual\":"     + String(motorManualState  ? "true" : "false");
  json += "}";
  return json;
}

// ─── LCD Helpers ─────────────────────────────────────────────────────────────
void updateLCD() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("T:");
  lcd.print(temperature, 1);
  lcd.print("C H:");
  lcd.print((int)humidity);
  lcd.print("%");

  lcd.setCursor(0, 1);
  lcd.print("V:");
  lcd.print(dcVoltage, 1);
  lcd.print("V ");
  if (smokeDetected) {
    lcd.print("SMOKE!");
  } else if (dcVoltage > HIGH_VOLT_THRESHOLD) {
    lcd.print("HIGH V!");
  } else if (temperature >= HIGH_TEMP_THRESHOLD) {
    lcd.print("HOT!");
  } else {
    lcd.print("OK");
  }
}

// ─── Setup ───────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  // LCD
  Wire.begin();       // SDA=D2, SCL=D1
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("ZeroFlame v1.0");
  lcd.setCursor(0, 1);
  lcd.print("Starting...");

  // Pins
  pinMode(SMOKE_PIN,   INPUT);
  pinMode(BUZZER_PIN,  OUTPUT);
  pinMode(FAN_RELAY,   OUTPUT);
  pinMode(MOTOR_RELAY, OUTPUT);
  digitalWrite(FAN_RELAY,   HIGH); // Relay OFF (active LOW)
  digitalWrite(MOTOR_RELAY, HIGH);
  digitalWrite(BUZZER_PIN,  LOW);

  dht.begin();

  // WiFi
  WiFi.begin(ssid, password);
  lcd.clear();
  lcd.print("Connecting WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    lcd.setCursor(15, 1);
    static bool dot = false;
    lcd.print(dot ? "." : " ");
    dot = !dot;
  }
  Serial.println("\nIP: " + WiFi.localIP().toString());

  lcd.clear();
  lcd.print("WiFi OK!");
  lcd.setCursor(0, 1);
  String ip = WiFi.localIP().toString();
  lcd.print(ip.substring(0, 16));
  delay(3000);

  // Routes
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    req->send_P(200, "text/html", HTML_PAGE);
  });

  server.on("/data", HTTP_GET, [](AsyncWebServerRequest* req) {
    req->send(200, "application/json", buildJSON());
  });

  server.on("/relay", HTTP_GET, [](AsyncWebServerRequest* req) {
    if (req->hasParam("type") && req->hasParam("state")) {
      String type  = req->getParam("type")->value();
      int    state = req->getParam("state")->value().toInt();
      if (type == "motor") motorManualState  = (state == 1);
      if (type == "fan")   fanManualOverride = (state == 1);
    }
    req->send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
    if (req->hasParam("fanTempEnable")) {
      fanTempEnable = (req->getParam("fanTempEnable")->value().toInt() == 1);
    }
    if (req->hasParam("fanTempThreshold")) {
      float val = req->getParam("fanTempThreshold")->value().toFloat();
      if (val >= 20.0 && val <= 60.0) fanTempThreshold = val;
    }
    req->send(200, "application/json", "{\"ok\":true}");
  });

  server.begin();
  Serial.println("Server started");
  lcd.clear();
  lcd.print("Server Ready");
  delay(1500);
}

// ─── Loop ────────────────────────────────────────────────────────────────────
void loop() {
  unsigned long now = millis();

  if (now - previousMillis >= sensorInterval) {
    previousMillis = now;

    // DHT
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    if (!isnan(t)) temperature = t;
    if (!isnan(h)) humidity    = h;

    // Smoke (LOW = detected on most MQ-2 digital modules)
    smokeDetected = (digitalRead(SMOKE_PIN) == LOW);

    // Voltage (calibrate multiplier for your divider)
    int   raw   = analogRead(VOLT_PIN);
    float vOut  = (raw / 1024.0) * 3.3;
    dcVoltage   = vOut * 5.15;  // ← Adjust based on your voltage divider ratio

    Serial.printf("[SBM] T:%.1f H:%.0f Smoke:%s V:%.2f\n",
                  temperature, humidity,
                  smokeDetected ? "YES" : "NO", dcVoltage);

    updateLCD();
  }

  // ── Relay Logic ──────────────────────────────────────────────────────────
  // Motor: manual ON + no alarm conditions
  bool motorAllowed    = motorManualState && !smokeDetected && (dcVoltage <= HIGH_VOLT_THRESHOLD);
  digitalWrite(MOTOR_RELAY, motorAllowed ? LOW : HIGH);

  // Fan: auto ON if smoke detected OR temp >= threshold OR manual override
  bool fanTempTriggered = fanTempEnable && (temperature >= fanTempThreshold);
  bool fanOn            = smokeDetected || fanManualOverride || fanTempTriggered;
  digitalWrite(FAN_RELAY, fanOn ? LOW : HIGH);

  // ── Buzzer: beep pattern on any alarm ────────────────────────────────────
  bool alarm = smokeDetected || (dcVoltage > HIGH_VOLT_THRESHOLD) || (temperature >= HIGH_TEMP_THRESHOLD);
  if (alarm) {
    digitalWrite(BUZZER_PIN, (now % 800 < 400) ? HIGH : LOW);
  } else {
    digitalWrite(BUZZER_PIN, LOW);
  }

  delay(50);
}
