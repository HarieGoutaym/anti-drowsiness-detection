/* Full ESP32 Anti-Drowsiness System
   - Blynk cloud + local AP dashboard
   - Calibration with client-side countdown
   - Gradual alert confirmation
   - Reset clears all state and shows instructions
   - Improved buzzer/motor behavior
   - Fixed calibration page (clean countdown & single back link)
*/

#define BLYNK_TEMPLATE_ID   "TMPL3bCcyR2_D"
#define BLYNK_TEMPLATE_NAME "Driver Drowsiness Detector"
#define BLYNK_AUTH_TOKEN    "xdfZAEoNdKB9sb5pkihUQjbkhcUCoKTz"

#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <WiFi.h>
#include <WebServer.h>
#include <BlynkSimpleEsp32.h>

// ===== PINS =====
#define EYE_SENSOR 32
#define LED_PIN    25
#define MOTOR_PIN  27
#define BUZZER_PIN 26

// ===== WIFI (change these) =====
char ssid[] = "Harie";       // <- set your Wi-Fi SSID
char pass[] = "123456789";   // <- set your Wi-Fi password

const char* ap_ssid = "ESP32_Drowsiness";
const char* ap_pass = "12345678";

// ===== OBJECTS =====
Adafruit_MPU6050 mpu;
WebServer server(80);

// ===== BLYNK VIRTUAL PINS =====
#define VPIN_ALERT   V0
#define VPIN_PITCH   V1
#define VPIN_PERCLOS V2

// ===== TIMERS & FILTERS =====
const unsigned long SAMPLE_INTERVAL = 200UL; // ms
unsigned long lastSampleMillis = 0;
float pitchFiltered = 0.0f;
const float PITCH_ALPHA = 0.15f;

// ===== THRESHOLDS =====
const unsigned long BLINK_LONG_MS   = 150UL;
const unsigned long BLINK_SLEEPY_MS = 400UL;
const unsigned long MICROSLEEP_MS   = 500UL;
const float PERCLOS_WARN   = 0.20f;
const float PERCLOS_DROWSY = 0.40f;
const float SHAKE_THRESHOLD_DPS = 180.0f;
const unsigned long SHAKE_COOLDOWN_MS = 1200UL;

// ===== PERCLOS WINDOW (60s) =====
const unsigned long PERCLOS_WINDOW_S = 60UL;
const int PERCLOS_SAMPLES = PERCLOS_WINDOW_S * (1000 / SAMPLE_INTERVAL);
bool perclosBuffer[PERCLOS_SAMPLES];
int perclosIndex = 0;
int perclosCount = 0;

// ===== STATE =====
bool calibrated = false;
float baselinePitch = 0.0f;
bool eyePolarityClosedLow = true; // assumed polarity
bool eyeClosed = false;
unsigned long eyeClosedStart = 0;
unsigned long lastShakeMillis = 0;

// ===== RAW / CONFIRMED ALERT LOGIC =====
int rawLevel = 0;               // immediate detection from thresholds (0..3)
int alertLevel = 0;             // confirmed active alert level (0..3)
unsigned long rawLevelStart = 0;
unsigned long levelConfirmMs[4] = {0, 400UL, 1200UL, 200UL}; // confirm durations
unsigned long levelReleaseMs[4] = {0, 800UL, 3000UL, 3000UL}; // release durations

// ===== BUZZER / TONE OVERRIDE =====
int continuousToneFreq = 0;
bool overrideActive = false;
unsigned long overrideEnd = 0;
void toneOverride(int freq, unsigned long dur) {
  tone(BUZZER_PIN, freq);
  overrideActive = true;
  overrideEnd = millis() + dur;
}
void updateToneState() {
  if (overrideActive && millis() >= overrideEnd) {
    overrideActive = false;
    if (continuousToneFreq > 0) tone(BUZZER_PIN, continuousToneFreq);
    else noTone(BUZZER_PIN);
  }
}

// motor pulsing for level 2
unsigned long motorPulseOnMs = 300;
unsigned long motorPulseOffMs = 300;
unsigned long motorPulseNextChange = 0;
bool motorPulseState = false;

// prev alert for Blynk event transition
int prevAlertLevel = 0;

// global last change timestamp for UI
unsigned long g_lastChangeTs = 0UL;

// MPU OK flag
bool mpuOK = false;

// ===== HTML: MAIN DASHBOARD =====
String htmlMain() {
  return R"====(
<!doctype html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Driver Drowsiness Dashboard</title>
<style>
body{font-family:Segoe UI,Arial;background:#071017;color:#e6eef6;margin:0;padding:18px}
.container{max-width:720px;margin:12px auto}
.header{display:flex;align-items:center;gap:12px}
.logo{font-size:26px;color:#00bfff;font-weight:800}
.card{background:#0f1620;padding:18px;border-radius:12px;margin-top:14px;box-shadow:0 6px 18px rgba(0,0,0,0.6)}
.row{display:flex;gap:12px;align-items:center;justify-content:space-between;margin:8px 0}
.value{font-weight:700;font-size:20px}
.small{color:#93a6b1;font-size:13px}
.btn{background:#00bfff;color:#021;border:none;padding:8px 12px;border-radius:10px;cursor:pointer;font-weight:700}
.warn{background:#ffcc00;color:#111;padding:8px;border-radius:8px;font-weight:700;margin-bottom:10px}
.badge{display:inline-block;padding:8px 12px;border-radius:8px;font-weight:700;margin-top:10px}
#historyCanvas{width:100%;height:48px;border-radius:6px}
</style>
</head>
<body>
<div class="container">
  <div class="header"><div class="logo">🚗 Drowsiness Detector</div></div>

  <div id="calBanner" class="warn" style="display:none">⚠️ Please wear the device and calibrate</div>

  <div class="card">
    <div class="row"><div>Eye Status</div><div id="eye" class="value">—</div></div>
    <div class="row"><div>Raw Level</div><div id="raw" class="value">0</div></div>
    <div class="row"><div>Confirmed Level</div><div id="alert" class="value">0</div></div>
    <div class="row"><div>Pitch (deg)</div><div id="pitch" class="value">—</div></div>
    <div class="row"><div>PERCLOS (60s)</div><div id="perclos" class="value">—</div></div>

    <div style="margin-top:12px" class="small">Thresholds: blink&gt;150ms(L1); blink&gt;400ms or PERCLOS&gt;20%(L2); microsleep &gt;500ms or PERCLOS &gt;40%(L3).</div>

    <div style="margin-top:12px">
      <button class="btn" onclick="startCal()">Calibrate</button>
      <button class="btn" onclick="doReset()">Reset</button>
      <div id="statusBadge" class="badge" style="margin-left:12px;background:#0b3f1a;color:#d1f7d6">OK</div>
    </div>

    <div style="margin-top:12px">
      <canvas id="historyCanvas"></canvas>
    </div>
    <div class="small" style="margin-top:8px">Last Level Change: <span id="lastChange">—</span></div>
  </div>
</div>

<script>
let history = [];
const maxHistory = 60;
function drawHistory(){
  const c = document.getElementById('historyCanvas');
  if(!c) return;
  const ctx = c.getContext('2d');
  c.width = c.clientWidth * devicePixelRatio;
  c.height = c.clientHeight * devicePixelRatio;
  ctx.scale(devicePixelRatio, devicePixelRatio);
  ctx.clearRect(0,0,c.clientWidth,c.clientHeight);
  ctx.fillStyle = '#071017';
  ctx.fillRect(0,0,c.clientWidth,c.clientHeight);
  if(history.length==0) return;
  const w = c.clientWidth;
  const h = c.clientHeight;
  // draw perclos line
  ctx.beginPath();
  for(let i=0;i<history.length;i++){
    let x = (i / maxHistory) * w;
    let y = h - (history[i].perclos * h);
    if(i==0) ctx.moveTo(x,y); else ctx.lineTo(x,y);
  }
  ctx.strokeStyle = '#3ad29f'; ctx.lineWidth = 2; ctx.stroke();
  // draw level markers
  for(let i=0;i<history.length;i++){
    let x = (i / maxHistory) * w;
    let lvl = history[i].level;
    if(lvl>0){
      ctx.fillStyle = lvl==3? '#ff5b5b' : (lvl==2? '#ffb86b' : '#ffd36b');
      ctx.fillRect(x-1,h-8,4,6);
    }
  }
}

async function fetchStatus(){
  try{
    const r = await fetch('/status',{cache:'no-store'});
    const j = await r.json();
    document.getElementById('eye').innerText = j.eye? 'Closed':'Open';
    document.getElementById('raw').innerText = j.raw;
    document.getElementById('alert').innerText = j.alert;
    document.getElementById('pitch').innerText = j.pitch.toFixed(1);
    document.getElementById('perclos').innerText = (j.perclos*100).toFixed(1) + '%';
    document.getElementById('calBanner').style.display = j.calibrated? 'none' : 'block';
    document.getElementById('lastChange').innerText = j.lastChange ? new Date(j.lastChange*1000).toLocaleTimeString() : '—';
    // badge
    const badge = document.getElementById('statusBadge');
    if(!j.calibrated){
      badge.style.background = '#ffcc00'; badge.style.color = '#111'; badge.innerText = 'Please Calibrate';
    } else if(j.alert==0){
      badge.style.background = '#0b3f1a'; badge.style.color = '#d1f7d6'; badge.innerText = 'OK — Stay Alert';
    } else if(j.alert==1){
      badge.style.background = '#44432f'; badge.style.color = '#ffeb9a'; badge.innerText = 'Mild drowsiness';
    } else if(j.alert==2){
      badge.style.background = '#6a3b00'; badge.style.color = '#fff1c6'; badge.innerText = 'Warning — Take a break soon';
    } else if(j.alert==3){
      badge.style.background = '#5b0505'; badge.style.color = '#ffd2d2'; badge.innerText = 'Danger — Stop driving & rest';
    }
    // history
    history.push({level:j.alert, perclos:j.perclos});
    if(history.length>maxHistory) history.shift();
    drawHistory();
  }catch(e){
    // silently ignore while server unavailable
  }
}
setInterval(fetchStatus,800); fetchStatus();

function startCal(){ location.href = '/calibrate'; }
function doReset(){ fetch('/reset').then(()=>{ location.href = '/'; }); }
</script>
</body>
</html>
)====";
}

// ===== CORRECTED CALIBRATION PAGE (countdown -> start_cal) =====
String htmlCalibratePage() {
  return R"====(
<!doctype html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Calibration</title>
<style>
body{background:#071017;color:#fff;font-family:Segoe UI,Arial;text-align:center;padding:24px}
.count{font-size:72px;font-weight:900;margin:12px}
.btn{background:#00bfff;color:#021;border:none;padding:10px 14px;border-radius:10px;cursor:pointer;font-weight:700}
.status{margin-top:16px;font-size:20px;font-weight:600}
</style>
</head>
<body>
<h2>Calibration</h2>
<p>Wear device, keep head upright and eyes open.</p>
<div id="count" class="count">3</div>
<div id="controls"><button class="btn" onclick="startNow()">Start Now</button></div>
<div id="status" class="status"></div>

<script>
let count = 3;
const countElem = document.getElementById('count');
const statusElem = document.getElementById('status');
const controls = document.getElementById('controls');

let timer = setInterval(()=>{
  count--;
  if(count > 0){
    countElem.innerText = count;
  } else {
    clearInterval(timer);
    countElem.innerText = "⏳";
    controls.style.display = 'none';
    statusElem.innerText = "Calibrating...";
    beginCalibration();
  }
},1000);

function startNow(){
  clearInterval(timer);
  countElem.innerText = "⏳";
  controls.style.display = 'none';
  statusElem.innerText = "Calibrating...";
  beginCalibration();
}

function beginCalibration(){
  fetch('/start_cal')
  .then(r=>r.text())
  .then(txt=>{
    document.body.innerHTML = txt;
  })
  .catch(e=>{
    statusElem.innerText = 'Calibration failed: ' + e;
  });
}
</script>
</body>
</html>
)====";
}

// ===== CALIBRATION DONE PAGE (single back link) =====
String htmlCalDone() {
  return R"====(
<!doctype html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Calibration Done</title>
<style>
body{background:#071017;color:#fff;font-family:Segoe UI,Arial;text-align:center;padding:24px}
.card{background:#0f1620;padding:18px;border-radius:12px;max-width:500px;margin:50px auto}
.ok{color:#0b6;background:#d4fdd8;padding:8px 12px;border-radius:8px;display:inline-block;margin:8px}
.btn{background:#00bfff;color:#021;border:none;padding:10px 14px;border-radius:10px;text-decoration:none;font-weight:700}
</style></head>
<body>
<div class="card">
<h2>✅ Calibration complete</h2>
<p class="ok">Baseline pitch saved successfully.</p>
<a href="/" class="btn">Back to Dashboard</a>
</div>
</body></html>
)====";
}

// ===== CALIBRATION (blocking ~4s) =====
void performCalibration() {
  const unsigned long DUR = 4000UL;
  const unsigned long SAMPLE_MS = 50UL;
  unsigned long t0 = millis();
  float sum = 0.0f;
  int n = 0;
  Serial.println("Calibration started: keep head upright, eyes open...");
  while (millis() - t0 < DUR) {
    sensors_event_t a, g, temp;
    if (mpuOK) {
      mpu.getEvent(&a, &g, &temp);
      float p = atan2(a.acceleration.x,
                      sqrt(a.acceleration.y * a.acceleration.y + a.acceleration.z * a.acceleration.z)) * 180.0 / PI;
      sum += p; n++;
    }
    delay(SAMPLE_MS);
  }
  if (n > 0) baselinePitch = sum / n;
  calibrated = true;
  Serial.printf("Calibration complete: baseline pitch = %.2f deg\n", baselinePitch);
}

// ===== SEND TO BLYNK & LOG EVENT =====
void sendToBlynk(int level, float pitch, float perclos) {
  static unsigned long lastSend = 0;
  if (millis() - lastSend < 1000) return;
  lastSend = millis();

  Blynk.virtualWrite(VPIN_ALERT, level);
  Blynk.virtualWrite(VPIN_PITCH, pitch);
  Blynk.virtualWrite(VPIN_PERCLOS, perclos * 100.0);

  if (level >= 3 && prevAlertLevel < 3) {
    Blynk.logEvent("drowsy_alert", "⚠️ Drowsiness Detected!");
  }
  prevAlertLevel = level;
}

// ===== APPLY OUTPUTS (non-blocking) =====
void applyOutputs(int level) {
  unsigned long now = millis();
  static unsigned long blinkLast = 0;

  if (level == 0) {
    digitalWrite(LED_PIN, LOW);
    digitalWrite(MOTOR_PIN, LOW);
    continuousToneFreq = 0;
    if (!overrideActive) noTone(BUZZER_PIN);
  } else if (level == 1) {
    if (now - blinkLast > 350) { digitalWrite(LED_PIN, !digitalRead(LED_PIN)); blinkLast = now; }
    digitalWrite(MOTOR_PIN, LOW);
    continuousToneFreq = 0;
  } else if (level == 2) {
    // motor pulse
    if (now >= motorPulseNextChange) {
      motorPulseState = !motorPulseState;
      digitalWrite(MOTOR_PIN, motorPulseState ? HIGH : LOW);
      motorPulseNextChange = now + (motorPulseState ? motorPulseOnMs : motorPulseOffMs);
    }
    digitalWrite(LED_PIN, HIGH);
    continuousToneFreq = 0;
    if (!overrideActive) noTone(BUZZER_PIN);
  } else if (level == 3) {
    digitalWrite(LED_PIN, HIGH);
    digitalWrite(MOTOR_PIN, HIGH);
    continuousToneFreq = 1200;
    if (!overrideActive) tone(BUZZER_PIN, continuousToneFreq);
  }
}

// ===== SERVER ROUTES & SETUP =====
void setup() {
  Serial.begin(115200);
  pinMode(EYE_SENSOR, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
  pinMode(MOTOR_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW); digitalWrite(MOTOR_PIN, LOW); noTone(BUZZER_PIN);

  for (int i = 0; i < PERCLOS_SAMPLES; ++i) perclosBuffer[i] = false;
  perclosIndex = 0; perclosCount = 0;

  // attempt WiFi
  Serial.print("Connecting to WiFi");
  WiFi.begin(ssid, pass);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 8000UL) {
    delay(300); Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nConnected to Wi-Fi, IP: " + WiFi.localIP().toString());
    Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);
  } else {
    Serial.println("\nWi-Fi failed — starting AP: " + String(ap_ssid));
    WiFi.softAP(ap_ssid, ap_pass);
    Serial.print("AP IP: "); Serial.println(WiFi.softAPIP());
  }

  // init MPU once
  if (!mpu.begin()) {
    Serial.println("MPU6050 not found — tilt/shake will be limited.");
    mpuOK = false;
  } else {
    mpuOK = true;
    mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
    mpu.setGyroRange(MPU6050_RANGE_500_DEG);
    mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
    Serial.println("MPU6050 ready");
  }

  // server routes
  server.on("/", []() {
    server.sendHeader("Content-Type", "text/html; charset=utf-8");
    server.send(200, "text/html", htmlMain());
  });

  server.on("/status", []() {
    float perclos = perclosCount / (float)PERCLOS_SAMPLES;
    char buf[400];
    snprintf(buf, sizeof(buf),
             "{\"alert\":%d,\"raw\":%d,\"pitch\":%.2f,\"perclos\":%.3f,\"calibrated\":%d,\"eye\":%d,\"lastChange\":%lu}",
             alertLevel, rawLevel, pitchFiltered, perclos, calibrated ? 1 : 0, eyeClosed ? 1 : 0, (unsigned long)g_lastChangeTs);
    server.sendHeader("Content-Type", "application/json; charset=utf-8");
    server.send(200, "application/json", buf);
  });

  server.on("/calibrate", []() {
    server.sendHeader("Content-Type", "text/html; charset=utf-8");
    server.send(200, "text/html", htmlCalibratePage());
  });

  server.on("/start_cal", []() {
    server.sendHeader("Content-Type", "text/html; charset=utf-8");
    performCalibration();
    server.send(200, "text/html", htmlCalDone());
  });

  // FULL RESET: clear buffers, alerts, calibration and show instructions
  server.on("/reset", []() {
    // clear runtime state
    alertLevel = 0; rawLevel = 0; prevAlertLevel = 0;
    eyeClosed = false; eyeClosedStart = 0;
    baselinePitch = 0.0f; calibrated = false;

    perclosCount = 0; perclosIndex = 0;
    for (int i = 0; i < PERCLOS_SAMPLES; ++i) perclosBuffer[i] = false;

    // stop outputs
    digitalWrite(LED_PIN, LOW); digitalWrite(MOTOR_PIN, LOW); noTone(BUZZER_PIN);
    continuousToneFreq = 0; overrideActive = false; overrideEnd = 0;

    g_lastChangeTs = millis() / 1000UL;

    server.sendHeader("Content-Type", "text/html; charset=utf-8");
    String html = R"====(
      <!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
      <title>Device Reset</title>
      <style>
        body{background:#071017;color:#e6eef6;font-family:Segoe UI,Arial;text-align:center;padding:24px}
        .card{background:#0f1620;padding:18px;border-radius:12px;margin:24px auto;max-width:600px}
        .ok{color:#d1f7d6;background:#0b3f1a;padding:10px;border-radius:8px;display:inline-block;margin:8px;}
        .info{color:#fff;background:#0b3f66;padding:10px;border-radius:8px;display:inline-block;margin:8px;}
        .action{color:#111;background:#00bfff;padding:10px 14px;border-radius:10px;display:inline-block;margin-top:12px;text-decoration:none;font-weight:700;}
      </style>
      </head><body>
      <div class="card">
        <h2 style="color:#00bfff">✅ Device Reset</h2>
        <p class="ok">All alerts and internal buffers cleared.</p>
        <p class="info">Calibration has been cleared — the device will ask you to wear it and calibrate again.</p>
        <p style="text-align:left;margin-top:12px">
          <strong>Steps for driver:</strong>
          <ol style="text-align:left;max-width:480px;margin:8px auto 0;">
            <li>Wear the device snugly.</li>
            <li>Keep head upright and eyes open.</li>
            <li>Open the dashboard and press <em>Calibrate</em>.</li>
            <li>Wait for the 3–2–1 countdown and for calibration to finish.</li>
          </ol>
        </p>
        <a class="action" href="/">Back to Dashboard</a>
      </div>
      </body></html>
    )====";
    server.send(200, "text/html", html);
  });

  server.begin();
  Serial.println("Local dashboard ready");
}

// ===== MAIN LOOP =====
void loop() {
  server.handleClient();
  if (WiFi.status() == WL_CONNECTED) Blynk.run();
  updateToneState();

  unsigned long now = millis();

  // if not calibrated: reminder & skip detection
  if (!calibrated) {
    static unsigned long lastRem = 0;
    if (now - lastRem > 3000UL) {
      lastRem = now;
      toneOverride(1100, 300);
      digitalWrite(LED_PIN, HIGH);
      delay(120);
      digitalWrite(LED_PIN, LOW);
    }
    return;
  }

  // SAMPLE (PERCLOS + eye)
  if (now - lastSampleMillis >= SAMPLE_INTERVAL) {
    lastSampleMillis = now;
    int raw = digitalRead(EYE_SENSOR);
    bool closed = eyePolarityClosedLow ? (raw == LOW) : (raw == HIGH);

    if (perclosBuffer[perclosIndex]) perclosCount--;
    perclosBuffer[perclosIndex] = closed;
    if (closed) perclosCount++;
    perclosIndex++; if (perclosIndex >= PERCLOS_SAMPLES) perclosIndex = 0;

    if (closed && !eyeClosed) { eyeClosed = true; eyeClosedStart = now; }
    else if (!closed && eyeClosed) { eyeClosed = false; eyeClosedStart = 0; }
  }

  // MPU reading
  sensors_event_t a, g, temp;
  if (mpuOK) {
    mpu.getEvent(&a, &g, &temp);
    float pitch = atan2(a.acceleration.x,
                        sqrt(a.acceleration.y * a.acceleration.y + a.acceleration.z * a.acceleration.z)) * 180.0 / PI;
    pitchFiltered = PITCH_ALPHA * pitch + (1.0f - PITCH_ALPHA) * pitchFiltered;

    float gx = g.gyro.x * 180.0 / PI;
    float gy = g.gyro.y * 180.0 / PI;
    float gz = g.gyro.z * 180.0 / PI;
    float mag = sqrt(gx*gx + gy*gy + gz*gz);
    if (mag > SHAKE_THRESHOLD_DPS && (now - lastShakeMillis) > SHAKE_COOLDOWN_MS) {
      toneOverride(1800, 220);
      lastShakeMillis = now;
      if (rawLevel < 2) rawLevel = 2; // bump raw detection
      rawLevelStart = now;
    }
  }

  // compute perclos & durations
  float perclos = perclosCount / (float)PERCLOS_SAMPLES;
  unsigned long closedDur = eyeClosed ? (now - eyeClosedStart) : 0;

  // determine immediate rawLevel
  int newRaw = 0;
  if (closedDur >= MICROSLEEP_MS) newRaw = 3;
  else if (perclos >= PERCLOS_DROWSY) newRaw = 3;
  else if ((closedDur >= BLINK_SLEEPY_MS) && (fabs(pitchFiltered - baselinePitch) >= 20.0)) newRaw = 3;
  else if (perclos >= PERCLOS_WARN) newRaw = 2;
  else if (closedDur >= BLINK_SLEEPY_MS) newRaw = 2;
  else if (fabs(pitchFiltered - baselinePitch) >= 20.0) newRaw = 2;
  else if (closedDur >= BLINK_LONG_MS) newRaw = 1;
  else if (fabs(pitchFiltered - baselinePitch) >= 10.0) newRaw = 1;
  else newRaw = 0;

  // track raw start
  if (newRaw != rawLevel) {
    rawLevel = newRaw;
    rawLevelStart = now;
  }

  // confirm escalation or release
  int confirmed = alertLevel;
  if (rawLevel > alertLevel) {
    unsigned long need = levelConfirmMs[rawLevel];
    if (now - rawLevelStart >= need) confirmed = rawLevel;
  } else if (rawLevel < alertLevel) {
    static unsigned long releaseStart = 0;
    static int releaseSeen = -1;
    if (rawLevel != releaseSeen) {
      releaseSeen = rawLevel;
      releaseStart = now;
    }
    unsigned long needRelease = levelReleaseMs[alertLevel];
    if (now - releaseStart >= needRelease) confirmed = rawLevel;
    else confirmed = alertLevel;
  }

  if (confirmed != alertLevel) {
    alertLevel = confirmed;
    g_lastChangeTs = now / 1000UL;
    Serial.printf("Alert changed -> %d (raw=%d)\n", alertLevel, rawLevel);
  }

  // apply outputs & send
  applyOutputs(alertLevel);
  sendToBlynk(alertLevel, pitchFiltered, perclos);

  delay(5);
}
