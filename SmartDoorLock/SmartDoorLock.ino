/*
 * Smart Door Lock System with Two-Factor Authentication & Security Alerts
 * Standalone ESP32 Wi-Fi Hotspot (Access Point) Edition — 100% Offline Local Dashboard
 *
 * Board: NodeMCU-ESP32 / DOIT ESP32 DEVKIT V1 (30-Pin)
 *
 * Hotspot Credentials:
 *   SSID: SmartDoorLock
 *   PASS: 88888888
 *   URL:  http://192.168.4.1  (auto-opens via Captive Portal on phones, or http://smartlock.local)
 *
 * Features:
 *  - Standalone ESP32 Wi-Fi Hotspot (no router, no Bluetooth, no internet required)
 *  - Two-Factor Authentication (Factor 1: RFID-RC522 + Factor 2: 4x4 Keypad PIN)
 *  - Safe 12V Solenoid Lock control via BC547 + 1k ohm + 12V Relay (max 4s auto-relock)
 *  - 16x2 I2C LCD real-time status & masked PIN entry
 *  - Buzzer audio feedback & 3-strike intruder alarm (30s lockout)
 *  - One-click New RFID Card Enrollment + Live Security Alerts & Event Log
 *  - Persistent settings in ESP32 NVS (PIN, Auth Mode, Authorized RFID Cards)
 */

#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <LiquidCrystal_I2C.h>

// ===================== Hotspot Configuration ===================
const char* AP_SSID   = "SmartDoorLock";
const char* AP_PASS   = "88888888";
const char* MDNS_HOST = "smartlock";
const byte  DNS_PORT  = 53;

// ===================== Pin Configuration =======================
// Relay / Solenoid (via 1k ohm -> BC547 -> 12V Active-LOW Relay IN)
const int RELAY_PIN  = 26;
const int LED_PIN    = 2;
const int BUZZER_PIN = 15;

// RFID-RC522 (Hardware VSPI)
const int RFID_SS_PIN  = 5;
const int RFID_RST_PIN = 4;
const int RFID_SCK     = 18;
const int RFID_MISO    = 19;
const int RFID_MOSI    = 23;

// I2C LCD 16x2
const int I2C_SDA_PIN = 21;
const int I2C_SCL_PIN = 22;

// 4x4 Membrane Keypad (Pin 1..4 = Rows, Pin 5..8 = Cols)
const int ROW_PINS[4] = {13, 14, 27, 25};
const int COL_PINS[4] = {33, 32, 16, 17}; // GPIO 16 = RX2, GPIO 17 = TX2

const char KEYMAP[4][4] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};

// ===================== Timing Constants ========================
const unsigned long UNLOCK_DURATION_MS  = 4000;   // Safe 4s max solenoid pulse
const unsigned long PIN_TIMEOUT_MS      = 20000;  // 20s to enter PIN after RFID
const unsigned long LOCKOUT_DURATION_MS = 30000;  // 30s lockout after 3 failures
const unsigned long ALARM_DURATION_MS   = 10000;  // 10s audible siren on lockout
const unsigned long KEY_DEBOUNCE_MS     = 50;
const int MAX_FAILED_ATTEMPTS           = 3;
const int MAX_CARDS                     = 10;
const int MAX_LOGS                      = 25;

// ===================== Hardware & Network Objects ==============
MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);
LiquidCrystal_I2C* lcd = nullptr;
uint8_t lcdAddr = 0x27;
bool hasLcd = false;
bool hasRfid = false;

DNSServer dnsServer;
WebServer server(80);
Preferences prefs;

// ===================== System State ============================
enum LockState {
  STATE_LOCKED,
  STATE_WAIT_PIN,
  STATE_UNLOCKED,
  STATE_LOCKOUT
};

// 0 = 2FA (RFID + PIN), 1 = RFID Only, 2 = PIN Only
int authMode = 0;
String correctPin = "1234";

struct CardEntry {
  String uid;
  String label;
};

CardEntry authorizedCards[MAX_CARDS];
int cardCount = 0;

struct LogEntry {
  unsigned long uptimeSec;
  String level; // INFO, GRANTED, WARNING, ALERT
  String message;
};

LogEntry eventLogs[MAX_LOGS];
int logCount = 0;

LockState currentState = STATE_LOCKED;
String enteredPin = "";
String activeCardUid = "";
String activeCardLabel = "";
String lastScannedUid = "";
String pendingNewUid = "";
String activeAlertMessage = "";
bool securityAlertActive = false;
bool enrollMode = false;
unsigned long enrollUntilMs = 0;

int failedAttempts = 0;
unsigned long stateTimerMs = 0;
unsigned long alarmUntilMs = 0;
unsigned long lastAlarmToggleMs = 0;
bool alarmToneHigh = false;

// Temporary LCD overlay message
bool lcdTempActive = false;
unsigned long lcdTempUntilMs = 0;
String lcdLastLine1 = "";
String lcdLastLine2 = "";
unsigned long lastLcdRefreshMs = 0;

// Keypad debounce state
bool keyState[4][4] = {{false}};
unsigned long lastKeyChangeMs[4][4] = {{0}};

// ===================== Helpers =================================
String jsonEscape(const String& s) {
  String out;
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') continue;
    else out += c;
  }
  return out;
}

void addLog(const String& level, const String& msg) {
  if (logCount < MAX_LOGS) {
    for (int i = logCount; i > 0; i--) eventLogs[i] = eventLogs[i - 1];
    logCount++;
  } else {
    for (int i = MAX_LOGS - 1; i > 0; i--) eventLogs[i] = eventLogs[i - 1];
  }
  eventLogs[0].uptimeSec = millis() / 1000;
  eventLogs[0].level = level;
  eventLogs[0].message = msg;
  Serial.printf("[%lus][%s] %s\n", eventLogs[0].uptimeSec, level.c_str(), msg.c_str());
}

// ===================== Buzzer Helpers ==========================
void buzzerStop() {
  noTone(BUZZER_PIN);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
}

void beepShort(int freq = 2200, int durMs = 55) {
  tone(BUZZER_PIN, freq, durMs);
  delay(durMs + 10);
  buzzerStop();
}

void beepSuccess() {
  tone(BUZZER_PIN, 1600, 100);
  delay(120);
  tone(BUZZER_PIN, 2400, 180);
  delay(200);
  buzzerStop();
}

void beepError() {
  tone(BUZZER_PIN, 900, 160);
  delay(200);
  tone(BUZZER_PIN, 700, 220);
  delay(240);
  buzzerStop();
}

// ===================== LCD Helpers =============================
String pad16(String s) {
  if (s.length() > 16) return s.substring(0, 16);
  while (s.length() < 16) s += ' ';
  return s;
}

void writeLcd(const String& l1, const String& l2) {
  if (!hasLcd || lcd == nullptr) return;
  String p1 = pad16(l1);
  String p2 = pad16(l2);
  if (p1 != lcdLastLine1) {
    lcd->setCursor(0, 0);
    lcd->print(p1);
    lcdLastLine1 = p1;
  }
  if (p2 != lcdLastLine2) {
    lcd->setCursor(0, 1);
    lcd->print(p2);
    lcdLastLine2 = p2;
  }
}

void showTempLcd(const String& l1, const String& l2, unsigned long durMs = 2000) {
  lcdTempActive = true;
  lcdTempUntilMs = millis() + durMs;
  writeLcd(l1, l2);
}

void updateLcdForState() {
  if (lcdTempActive) {
    if ((long)(millis() - lcdTempUntilMs) < 0) return;
    lcdTempActive = false;
  }

  if (enrollMode) {
    unsigned long rem = 0;
    if (enrollUntilMs > millis()) rem = (enrollUntilMs - millis() + 999) / 1000;
    writeLcd("Enroll New Card", "Tap Card (" + String(rem) + "s)");
    return;
  }

  if (currentState == STATE_LOCKED) {
    if (authMode == 0) {
      writeLcd("Smart Door Lock", "Tap RFID Card...");
    } else if (authMode == 1) {
      writeLcd("Door Lock [RFID]", "Tap RFID Card...");
    } else {
      String stars = "";
      for (size_t i = 0; i < enteredPin.length(); i++) stars += '*';
      writeLcd("Enter PIN (#=OK)", stars.length() ? stars : "____  (*=Clear)");
    }
  } else if (currentState == STATE_WAIT_PIN) {
    unsigned long rem = 0;
    if (stateTimerMs > millis()) rem = (stateTimerMs - millis() + 999) / 1000;
    String l1 = "PIN (" + String(rem) + "s) #=OK";
    String stars = "";
    for (size_t i = 0; i < enteredPin.length(); i++) stars += '*';
    writeLcd(l1, stars.length() ? stars : "Enter PIN...");
  } else if (currentState == STATE_UNLOCKED) {
    unsigned long rem = 0;
    if (stateTimerMs > millis()) rem = (stateTimerMs - millis() + 999) / 1000;
    writeLcd("Access Granted!", "Unlocked: " + String(rem) + "s");
  } else if (currentState == STATE_LOCKOUT) {
    unsigned long rem = 0;
    if (stateTimerMs > millis()) rem = (stateTimerMs - millis() + 999) / 1000;
    writeLcd("SECURITY ALERT!", "Locked Out: " + String(rem) + "s");
  }
}

// ===================== Persistent Storage ======================
void saveCardsToPrefs() {
  prefs.putInt("cardCount", cardCount);
  for (int i = 0; i < cardCount; i++) {
    prefs.putString(("cid" + String(i)).c_str(), authorizedCards[i].uid);
    prefs.putString(("clb" + String(i)).c_str(), authorizedCards[i].label);
  }
}

void loadSettingsFromPrefs() {
  prefs.begin("smartlock", false);
  correctPin = prefs.getString("pin", "1234");
  authMode   = prefs.getInt("authMode", 0);
  cardCount  = prefs.getInt("cardCount", -1);

  if (cardCount <= 0) {
    cardCount = 2;
    authorizedCards[0] = {"80:F8:AD:54", "Owner Card 1"};
    authorizedCards[1] = {"40:25:B8:53", "Admin Card 2"};
    saveCardsToPrefs();
  } else {
    if (cardCount > MAX_CARDS) cardCount = MAX_CARDS;
    for (int i = 0; i < cardCount; i++) {
      authorizedCards[i].uid   = prefs.getString(("cid" + String(i)).c_str(), "");
      authorizedCards[i].label = prefs.getString(("clb" + String(i)).c_str(), "User");
    }
  }
}

int findAuthorizedCard(const String& uid) {
  for (int i = 0; i < cardCount; i++) {
    if (authorizedCards[i].uid.equalsIgnoreCase(uid)) return i;
  }
  return -1;
}

bool addAuthorizedCard(String uid, String label) {
  uid.trim();
  uid.toUpperCase();
  label.trim();
  if (uid.length() < 4) return false;
  if (label.length() == 0) label = "User Card";
  int idx = findAuthorizedCard(uid);
  if (idx != -1) {
    authorizedCards[idx].label = label;
    saveCardsToPrefs();
    return true;
  }
  if (cardCount >= MAX_CARDS) return false;
  authorizedCards[cardCount].uid = uid;
  authorizedCards[cardCount].label = label;
  cardCount++;
  saveCardsToPrefs();
  return true;
}

bool removeAuthorizedCard(const String& uid) {
  int idx = findAuthorizedCard(uid);
  if (idx == -1) return false;
  for (int i = idx; i < cardCount - 1; i++) {
    authorizedCards[i] = authorizedCards[i + 1];
  }
  cardCount--;
  saveCardsToPrefs();
  return true;
}

// ===================== Lock & Security Actions =================
void setSolenoid(bool unlock) {
  digitalWrite(RELAY_PIN, unlock ? HIGH : LOW);
  digitalWrite(LED_PIN,   unlock ? HIGH : LOW);
}

void triggerUnlock(const String& reason) {
  failedAttempts = 0;
  enteredPin = "";
  activeCardUid = "";
  activeCardLabel = "";
  alarmUntilMs = 0;
  buzzerStop();

  currentState = STATE_UNLOCKED;
  stateTimerMs = millis() + UNLOCK_DURATION_MS;
  setSolenoid(true);
  addLog("GRANTED", reason);
  beepSuccess();
  lcdTempActive = false;
  updateLcdForState();
}

void forceLock(const String& reason) {
  setSolenoid(false);
  enteredPin = "";
  activeCardUid = "";
  activeCardLabel = "";
  currentState = STATE_LOCKED;
  if (reason.length() > 0) addLog("INFO", reason);
  lcdTempActive = false;
  updateLcdForState();
}

void recordFailedAttempt(const String& detail) {
  failedAttempts++;
  securityAlertActive = true;
  activeAlertMessage = detail + " (" + String(failedAttempts) + "/" + String(MAX_FAILED_ATTEMPTS) + ")";
  addLog("WARNING", activeAlertMessage);

  if (failedAttempts >= MAX_FAILED_ATTEMPTS) {
    currentState = STATE_LOCKOUT;
    stateTimerMs = millis() + LOCKOUT_DURATION_MS;
    alarmUntilMs = millis() + ALARM_DURATION_MS;
    enteredPin = "";
    activeCardUid = "";
    activeCardLabel = "";
    setSolenoid(false);
    activeAlertMessage = "INTRUDER ALERT! 3 failed attempts - 30s lockout";
    addLog("ALERT", activeAlertMessage);
    lcdTempActive = false;
    updateLcdForState();
  } else {
    beepError();
    showTempLcd("Access Denied!", "Attempt " + String(failedAttempts) + "/" + String(MAX_FAILED_ATTEMPTS), 2000);
  }
}

void clearSecurityAlert() {
  securityAlertActive = false;
  activeAlertMessage = "";
  failedAttempts = 0;
  alarmUntilMs = 0;
  buzzerStop();
  if (currentState == STATE_LOCKOUT) currentState = STATE_LOCKED;
  addLog("INFO", "Security alert & lockout cleared by Admin");
  lcdTempActive = false;
  updateLcdForState();
}

// ===================== Input Handlers ==========================
void handleRfidScan() {
  if (!hasRfid) return;
  if (currentState == STATE_UNLOCKED || currentState == STATE_LOCKOUT) return;
  if (authMode == 2 && !enrollMode) return;

  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  String uid = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(rfid.uid.uidByte[i], HEX);
    if (i < rfid.uid.size - 1) uid += ":";
  }
  uid.toUpperCase();
  lastScannedUid = uid;

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();

  int idx = findAuthorizedCard(uid);
  if (enrollMode) {
    enrollMode = false;
    if (idx != -1) {
      beepShort(1500, 80);
      addLog("INFO", "Enroll scan: already registered (" + uid + ")");
      showTempLcd("Already Added!", authorizedCards[idx].label, 2500);
    } else {
      pendingNewUid = uid;
      beepShort(2200, 100);
      addLog("INFO", "New RFID card captured: " + uid);
      showTempLcd("New Card Ready!", uid, 3500);
    }
    return;
  }

  if (idx != -1) {
    String label = authorizedCards[idx].label;
    if (authMode == 1) {
      triggerUnlock("RFID Unlocked (" + label + " - " + uid + ")");
    } else {
      activeCardUid = uid;
      activeCardLabel = label;
      enteredPin = "";
      currentState = STATE_WAIT_PIN;
      stateTimerMs = millis() + PIN_TIMEOUT_MS;
      addLog("INFO", "Factor 1 OK: " + label + " (" + uid + ") - waiting for PIN");
      beepShort(2000, 80);
      showTempLcd("Card Verified!", "Now Enter PIN...", 1000);
    }
  } else {
    pendingNewUid = uid;
    recordFailedAttempt("Unauthorized RFID: " + uid);
  }
}

void handleKeyPress(char key) {
  if (currentState == STATE_LOCKOUT || currentState == STATE_UNLOCKED) {
    if (currentState == STATE_LOCKOUT) beepShort(600, 80);
    return;
  }

  // Idle shortcut: press 'A' to show Hotspot name & IP on LCD
  if (currentState == STATE_LOCKED && authMode != 2) {
    if (key == 'A') {
      beepShort(1800, 45);
      showTempLcd("AP:" + String(AP_SSID), WiFi.softAPIP().toString(), 4000);
    } else {
      beepShort(1200, 40);
      showTempLcd("2FA Active!", "Tap RFID First", 1500);
    }
    return;
  }

  beepShort(2200, 40);

  if (key == '*') {
    enteredPin = "";
    lcdTempActive = false;
    updateLcdForState();
    return;
  }

  if (key == 'D') {
    if (currentState == STATE_WAIT_PIN) forceLock("2FA PIN entry cancelled");
    else { enteredPin = ""; updateLcdForState(); }
    return;
  }

  if (key == '#') {
    if (enteredPin.length() == 0) return;
    if (enteredPin == correctPin) {
      if (currentState == STATE_WAIT_PIN) triggerUnlock("2FA Granted (" + activeCardLabel + " + PIN)");
      else triggerUnlock("PIN Access Granted");
    } else {
      String who = activeCardLabel.length() ? ("Wrong PIN for " + activeCardLabel) : "Wrong PIN entered";
      enteredPin = "";
      if (currentState == STATE_WAIT_PIN) {
        currentState = STATE_LOCKED;
        activeCardUid = "";
        activeCardLabel = "";
      }
      recordFailedAttempt(who);
    }
    return;
  }

  if (enteredPin.length() < 8) {
    enteredPin += key;
    if (currentState == STATE_WAIT_PIN) stateTimerMs = millis() + PIN_TIMEOUT_MS;
    lcdTempActive = false;
    updateLcdForState();
  }
}

void scanKeypad() {
  unsigned long now = millis();
  for (int r = 0; r < 4; r++) {
    pinMode(ROW_PINS[r], OUTPUT);
    digitalWrite(ROW_PINS[r], LOW);
    delayMicroseconds(40);
    for (int c = 0; c < 4; c++) {
      bool pressed = (digitalRead(COL_PINS[c]) == LOW);
      if (pressed != keyState[r][c] && (now - lastKeyChangeMs[r][c]) >= KEY_DEBOUNCE_MS) {
        keyState[r][c] = pressed;
        lastKeyChangeMs[r][c] = now;
        if (pressed) handleKeyPress(KEYMAP[r][c]);
      }
    }
    pinMode(ROW_PINS[r], INPUT);
  }
}

// ===================== Web Dashboard HTML ======================
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Smart Door Lock | Local Hotspot Dashboard</title>
<style>
  :root {
    --bg:#0b1120; --card:#111a2e; --border:#1e2d4d; --text:#e2e8f0; --muted:#94a3b8;
    --green:#10b981; --red:#ef4444; --amber:#f59e0b; --blue:#3b82f6;
  }
  * { box-sizing:border-box; margin:0; padding:0; font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif; }
  body { background:var(--bg); color:var(--text); min-height:100vh; padding:18px; }
  .wrap { max-width:960px; margin:0 auto; }
  header { display:flex; flex-wrap:wrap; justify-content:space-between; align-items:center; gap:12px; margin-bottom:18px; }
  h1 { font-size:1.35rem; font-weight:700; display:flex; align-items:center; gap:10px; }
  .pill { font-size:.78rem; padding:4px 10px; border-radius:999px; background:#1e293b; color:var(--muted); border:1px solid var(--border); }
  .alert-banner { display:none; background:rgba(239,68,68,.16); border:1px solid var(--red); color:#fecaca; padding:14px 16px; border-radius:12px; margin-bottom:14px; justify-content:space-between; align-items:center; gap:12px; animation:pulse 1.5s infinite; }
  .alert-banner.show { display:flex; }
  .new-card-box { display:none; background:rgba(16,185,129,.12); border:1px solid var(--green); border-radius:12px; padding:14px 16px; margin-bottom:14px; }
  .new-card-box.show { display:block; }
  .enroll-banner { display:none; background:rgba(59,130,246,.14); border:1px solid var(--blue); border-radius:12px; padding:12px 16px; margin-bottom:14px; justify-content:space-between; align-items:center; gap:10px; }
  .enroll-banner.show { display:flex; }
  @keyframes pulse { 0%,100%{box-shadow:0 0 0 0 rgba(239,68,68,.35)} 50%{box-shadow:0 0 0 8px rgba(239,68,68,0)} }
  .grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(270px,1fr)); gap:14px; margin-bottom:14px; }
  .card { background:var(--card); border:1px solid var(--border); border-radius:14px; padding:16px; }
  .card h2 { font-size:.88rem; color:var(--muted); text-transform:uppercase; letter-spacing:.05em; margin-bottom:10px; }
  .status-big { font-size:1.6rem; font-weight:800; margin:6px 0; }
  .st-locked { color:var(--blue); }
  .st-unlocked { color:var(--green); }
  .st-pin { color:var(--amber); }
  .st-lockout { color:var(--red); }
  .meta { font-size:.84rem; color:var(--muted); line-height:1.6; }
  .btn-row { display:flex; flex-wrap:wrap; gap:8px; margin-top:10px; }
  button { cursor:pointer; border:none; border-radius:9px; padding:9px 14px; font-weight:600; font-size:.85rem; color:#fff; transition:.15s; }
  button:hover { opacity:.9; transform:translateY(-1px); }
  .b-green { background:var(--green); }
  .b-red { background:var(--red); }
  .b-blue { background:var(--blue); }
  .b-amber { background:var(--amber); color:#111; }
  .b-gray { background:#334155; }
  input, select { background:#0f172a; border:1px solid var(--border); color:var(--text); border-radius:8px; padding:8px 10px; font-size:.85rem; width:100%; }
  .form-row { display:flex; gap:8px; margin-top:8px; align-items:center; }
  .card-item { display:flex; justify-content:space-between; align-items:center; padding:8px 10px; background:#0f172a; border:1px solid var(--border); border-radius:8px; margin-top:6px; font-size:.85rem; }
  .uid { font-family:ui-monospace,SFMono-Regular,Menlo,monospace; color:#93c5fd; font-weight:600; }
  .logs { max-height:260px; overflow-y:auto; display:flex; flex-direction:column; gap:6px; }
  .log { display:flex; align-items:center; gap:8px; font-size:.83rem; padding:7px 10px; background:#0f172a; border-radius:8px; border-left:3px solid var(--blue); }
  .log.GRANTED { border-left-color:var(--green); }
  .log.WARNING { border-left-color:var(--amber); }
  .log.ALERT { border-left-color:var(--red); background:rgba(239,68,68,.12); }
  .badge { font-size:.7rem; font-weight:700; padding:2px 6px; border-radius:5px; background:#1e293b; min-width:62px; text-align:center; }
  .toast { position:fixed; bottom:18px; right:18px; background:#1e293b; border:1px solid var(--blue); padding:10px 14px; border-radius:10px; font-size:.86rem; display:none; z-index:99; }
</style>
</head>
<body>
<div class="wrap">
  <header>
    <h1>Smart Door Lock <span class="pill">2FA Hotspot</span></h1>
    <div id="netInfo" class="pill">Connecting...</div>
  </header>

  <div id="alertBanner" class="alert-banner">
    <div><strong>SECURITY ALERT:</strong> <span id="alertText"></span></div>
    <button class="b-amber" onclick="api('/api/clear-alert')">Clear &amp; Silence</button>
  </div>

  <div id="enrollBanner" class="enroll-banner">
    <div><strong>ENROLL MODE ACTIVE:</strong> Tap a new RFID card on the reader now...</div>
    <button class="b-gray" onclick="api('/api/enroll/cancel')">Cancel</button>
  </div>

  <div id="newCardBox" class="new-card-box">
    <div style="display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;">
      <div><strong>New RFID Card Detected:</strong> <span id="newCardUid" class="uid" style="font-size:1rem;"></span></div>
      <span class="pill" style="color:#6ee7b7;border-color:var(--green);">Ready to Add</span>
    </div>
    <div class="form-row" style="margin-top:10px;">
      <input id="newCardLabel" placeholder="Card Name (optional, e.g. Guest / Card 3)">
      <button class="b-green" style="white-space:nowrap;" onclick="addPendingCard()">+ Add Card</button>
      <button class="b-gray" onclick="api('/api/enroll/cancel')">Dismiss</button>
    </div>
  </div>

  <div class="grid">
    <div class="card">
      <h2>Door Status</h2>
      <div id="lockState" class="status-big st-locked">--</div>
      <div class="meta">
        Failed Attempts: <strong id="fails">0/3</strong><br>
        Last RFID Scan: <span id="lastUid" class="uid">None</span><br>
        Hardware: <span id="hwInfo">--</span>
      </div>
      <div class="btn-row">
        <button class="b-green" onclick="api('/api/unlock')">Unlock (4s)</button>
        <button class="b-blue" onclick="api('/api/lock')">Force Lock</button>
        <button class="b-gray" onclick="api('/api/beep')">Test Buzzer</button>
      </div>
    </div>

    <div class="card">
      <h2>Authentication Settings</h2>
      <div class="meta">Current Mode:</div>
      <div class="form-row">
        <select id="authMode" onchange="saveMode()">
          <option value="0">2FA: RFID Card + Keypad PIN</option>
          <option value="1">RFID Card Only</option>
          <option value="2">Keypad PIN Only</option>
        </select>
      </div>
      <div class="meta" style="margin-top:12px;">Change Keypad PIN (4-8 digits):</div>
      <div class="form-row">
        <input id="newPin" type="password" maxlength="8" placeholder="New PIN (e.g. 1234)">
        <button class="b-blue" onclick="savePin()">Save</button>
      </div>
    </div>
  </div>

  <div class="grid">
    <div class="card">
      <h2>Authorized RFID Cards</h2>
      <div id="cardList"></div>
      <div class="form-row" style="margin-top:10px;">
        <input id="addUid" placeholder="UID (e.g. 80:F8:AD:54)">
        <input id="addLabel" placeholder="Name">
      </div>
      <div class="btn-row">
        <button class="b-green" onclick="api('/api/enroll/start')">Scan New Card</button>
        <button class="b-blue" onclick="addCard()">Add Manually</button>
        <button class="b-gray" onclick="useLastUid()">Use Last</button>
      </div>
    </div>

    <div class="card">
      <h2>Live Security &amp; Access Logs</h2>
      <div id="logList" class="logs"></div>
    </div>
  </div>
</div>
<div id="toast" class="toast"></div>

<script>
let lastScannedCache = '';
let pendingUidCache = '';

function toast(msg) {
  const t = document.getElementById('toast');
  t.textContent = msg; t.style.display = 'block';
  setTimeout(() => t.style.display = 'none', 2400);
}
async function api(url, body) {
  try {
    const opts = body ? { method:'POST', headers:{'Content-Type':'application/x-www-form-urlencoded'}, body } : { method:'POST' };
    const r = await fetch(url, opts);
    const j = await r.json();
    toast(j.msg || 'Done');
    setTimeout(refresh, 300);
  } catch (e) { toast('Request failed'); }
}
function addPendingCard() {
  if (!pendingUidCache) return toast('No new card detected');
  const label = document.getElementById('newCardLabel').value.trim() || 'User Card';
  api('/api/cards/add', 'uid=' + encodeURIComponent(pendingUidCache) + '&label=' + encodeURIComponent(label));
  document.getElementById('newCardLabel').value = '';
}
function useLastUid() {
  if (!lastScannedCache) return toast('No card scanned yet');
  document.getElementById('addUid').value = lastScannedCache;
}
function addCard() {
  const uid = document.getElementById('addUid').value.trim();
  const label = document.getElementById('addLabel').value.trim() || 'User';
  if (!uid) return toast('Enter card UID');
  api('/api/cards/add', 'uid=' + encodeURIComponent(uid) + '&label=' + encodeURIComponent(label));
  document.getElementById('addUid').value = '';
  document.getElementById('addLabel').value = '';
}
function delCard(uid) { api('/api/cards/remove', 'uid=' + encodeURIComponent(uid)); }
function savePin() {
  const pin = document.getElementById('newPin').value.trim();
  if (!/^[0-9]{4,8}$/.test(pin)) return toast('PIN must be 4-8 digits');
  api('/api/pin', 'pin=' + encodeURIComponent(pin));
  document.getElementById('newPin').value = '';
}
function saveMode() { api('/api/mode', 'mode=' + encodeURIComponent(document.getElementById('authMode').value)); }

async function refresh() {
  try {
    const r = await fetch('/api/status');
    const d = await r.json();
    document.getElementById('netInfo').textContent = 'Hotspot: ' + d.ssid + ' (' + d.ip + ') | Devices: ' + d.clients + ' | Up ' + d.uptime + 's';
    const st = document.getElementById('lockState');
    st.textContent = d.state + (d.remaining > 0 ? ' (' + d.remaining + 's)' : '');
    st.className = 'status-big ' + (d.state==='UNLOCKED'?'st-unlocked':d.state==='WAIT_PIN'?'st-pin':d.state==='LOCKOUT'?'st-lockout':'st-locked');
    document.getElementById('fails').textContent = d.failedAttempts + '/3';
    lastScannedCache = d.lastUid || '';
    document.getElementById('lastUid').textContent = d.lastUid || 'None';
    document.getElementById('hwInfo').textContent = 'RFID:' + (d.hasRfid?'OK':'ERR') + ' | LCD:' + (d.hasLcd?'OK':'ERR');

    const ab = document.getElementById('alertBanner');
    if (d.alertActive) { ab.classList.add('show'); document.getElementById('alertText').textContent = d.alertMsg; }
    else { ab.classList.remove('show'); }

    const eb = document.getElementById('enrollBanner');
    if (d.enrollMode) eb.classList.add('show'); else eb.classList.remove('show');

    pendingUidCache = d.pendingNewUid || '';
    const nb = document.getElementById('newCardBox');
    if (pendingUidCache) { nb.classList.add('show'); document.getElementById('newCardUid').textContent = pendingUidCache; }
    else { nb.classList.remove('show'); }

    if (document.activeElement.id !== 'authMode') document.getElementById('authMode').value = String(d.authMode);

    document.getElementById('cardList').innerHTML = d.cards.map(c =>
      `<div class="card-item"><div><span class="uid">${c.uid}</span> &mdash; ${c.label}</div><button class="b-red" style="padding:4px 9px;font-size:.76rem" onclick="delCard('${c.uid}')">Remove</button></div>`
    ).join('') || '<div class="meta">No cards registered</div>';

    document.getElementById('logList').innerHTML = d.logs.map(l =>
      `<div class="log ${l.level}"><span class="badge">${l.level}</span><span>[${l.t}s] ${l.msg}</span></div>`
    ).join('') || '<div class="meta">No events yet</div>';
  } catch (e) {}
}
refresh();
setInterval(refresh, 1500);
</script>
</body>
</html>
)rawliteral";

// ===================== Web Server Routes =======================
String stateName(LockState s) {
  switch (s) {
    case STATE_LOCKED:   return "LOCKED";
    case STATE_WAIT_PIN: return "WAIT_PIN";
    case STATE_UNLOCKED: return "UNLOCKED";
    case STATE_LOCKOUT:  return "LOCKOUT";
  }
  return "LOCKED";
}

void setupWebRoutes() {
  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html", INDEX_HTML);
  });

  server.on("/api/status", HTTP_GET, []() {
    unsigned long rem = 0;
    if ((currentState == STATE_UNLOCKED || currentState == STATE_WAIT_PIN || currentState == STATE_LOCKOUT) && stateTimerMs > millis()) {
      rem = (stateTimerMs - millis() + 999) / 1000;
    }

    String json = "{";
    json += "\"state\":\"" + stateName(currentState) + "\",";
    json += "\"remaining\":" + String(rem) + ",";
    json += "\"authMode\":" + String(authMode) + ",";
    json += "\"failedAttempts\":" + String(failedAttempts) + ",";
    json += "\"alertActive\":" + String(securityAlertActive ? "true" : "false") + ",";
    json += "\"alertMsg\":\"" + jsonEscape(activeAlertMessage) + "\",";
    json += "\"lastUid\":\"" + jsonEscape(lastScannedUid) + "\",";
    json += "\"pendingNewUid\":\"" + jsonEscape(pendingNewUid) + "\",";
    json += "\"enrollMode\":" + String(enrollMode ? "true" : "false") + ",";
    json += "\"ssid\":\"" + String(AP_SSID) + "\",";
    json += "\"ip\":\"" + WiFi.softAPIP().toString() + "\",";
    json += "\"clients\":" + String(WiFi.softAPgetStationNum()) + ",";
    json += "\"uptime\":" + String(millis() / 1000) + ",";
    json += "\"hasRfid\":" + String(hasRfid ? "true" : "false") + ",";
    json += "\"hasLcd\":" + String(hasLcd ? "true" : "false") + ",";

    json += "\"cards\":[";
    for (int i = 0; i < cardCount; i++) {
      if (i > 0) json += ",";
      json += "{\"uid\":\"" + jsonEscape(authorizedCards[i].uid) + "\",\"label\":\"" + jsonEscape(authorizedCards[i].label) + "\"}";
    }
    json += "],\"logs\":[";
    for (int i = 0; i < logCount; i++) {
      if (i > 0) json += ",";
      json += "{\"t\":" + String(eventLogs[i].uptimeSec) + ",\"level\":\"" + eventLogs[i].level + "\",\"msg\":\"" + jsonEscape(eventLogs[i].message) + "\"}";
    }
    json += "]}";
    server.send(200, "application/json", json);
  });

  server.on("/api/unlock", HTTP_POST, []() {
    triggerUnlock("Remote Web Unlock (4s)");
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Door unlocked for 4 seconds\"}");
  });

  server.on("/api/lock", HTTP_POST, []() {
    forceLock("Remote Web Force Lock");
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Door locked\"}");
  });

  server.on("/api/clear-alert", HTTP_POST, []() {
    clearSecurityAlert();
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Security alert cleared\"}");
  });

  server.on("/api/beep", HTTP_POST, []() {
    beepShort(2200, 120);
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Buzzer tested\"}");
  });

  server.on("/api/mode", HTTP_POST, []() {
    if (server.hasArg("mode")) {
      int m = server.arg("mode").toInt();
      if (m >= 0 && m <= 2) {
        authMode = m;
        prefs.putInt("authMode", authMode);
        enteredPin = "";
        if (currentState == STATE_WAIT_PIN) currentState = STATE_LOCKED;
        addLog("INFO", "Auth mode changed to " + String(m == 0 ? "2FA (RFID+PIN)" : m == 1 ? "RFID Only" : "PIN Only"));
        updateLcdForState();
        server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Auth mode updated\"}");
        return;
      }
    }
    server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid mode\"}");
  });

  server.on("/api/pin", HTTP_POST, []() {
    String pin = server.arg("pin");
    pin.trim();
    if (pin.length() >= 4 && pin.length() <= 8) {
      correctPin = pin;
      prefs.putString("pin", correctPin);
      addLog("INFO", "Keypad PIN updated via Dashboard");
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"PIN updated\"}");
    } else {
      server.send(400, "application/json", "{\"ok\":false,\"msg\":\"PIN must be 4-8 digits\"}");
    }
  });

  server.on("/api/enroll/start", HTTP_POST, []() {
    enrollMode = true;
    enrollUntilMs = millis() + 30000;
    pendingNewUid = "";
    beepShort(2000, 60);
    addLog("INFO", "Enroll mode started (30s) - tap a new RFID card");
    lcdTempActive = false;
    updateLcdForState();
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Tap a new RFID card within 30s\"}");
  });

  server.on("/api/enroll/cancel", HTTP_POST, []() {
    enrollMode = false;
    pendingNewUid = "";
    lcdTempActive = false;
    updateLcdForState();
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Dismissed\"}");
  });

  server.on("/api/cards/add", HTTP_POST, []() {
    String uid = server.arg("uid");
    String label = server.arg("label");
    if (addAuthorizedCard(uid, label)) {
      uid.trim();
      uid.toUpperCase();
      if (pendingNewUid.equalsIgnoreCase(uid)) {
        pendingNewUid = "";
        if (currentState != STATE_LOCKOUT) {
          failedAttempts = 0;
          securityAlertActive = false;
          activeAlertMessage = "";
        }
      }
      enrollMode = false;
      beepSuccess();
      showTempLcd("Card Added!", uid, 2500);
      addLog("INFO", "Authorized card added: " + uid + " (" + label + ")");
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Card added: " + jsonEscape(uid) + "\"}");
    } else {
      server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid UID or list full\"}");
    }
  });

  server.on("/api/cards/remove", HTTP_POST, []() {
    String uid = server.arg("uid");
    if (removeAuthorizedCard(uid)) {
      addLog("INFO", "Authorized card removed: " + uid);
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Card removed\"}");
    } else {
      server.send(404, "application/json", "{\"ok\":false,\"msg\":\"Card not found\"}");
    }
  });

  // Captive portal catch-all: automatically opens dashboard on phones/laptops
  server.onNotFound([]() {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString(), true);
    server.send(302, "text/plain", "");
  });

  server.begin();
}

// ===================== Setup & Main Loop =======================
void setup() {
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  Serial.begin(115200);
  delay(400);

  Serial.println("\n====================================================");
  Serial.println("  Smart Door Lock - Standalone Hotspot 2FA Edition");
  Serial.println("====================================================");

  for (int r = 0; r < 4; r++) pinMode(ROW_PINS[r], INPUT);
  for (int c = 0; c < 4; c++) pinMode(COL_PINS[c], INPUT_PULLUP);

  // I2C LCD
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
  for (uint8_t addr : { (uint8_t)0x27, (uint8_t)0x3F }) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      lcdAddr = addr;
      hasLcd = true;
      break;
    }
  }
  if (hasLcd) {
    lcd = new LiquidCrystal_I2C(lcdAddr, 16, 2);
    lcd->init();
    lcd->backlight();
    writeLcd("Smart Door Lock", "Starting AP...");
    Serial.printf("[OK] I2C LCD detected at 0x%02X\n", lcdAddr);
  }

  // RFID-RC522
  SPI.begin(RFID_SCK, RFID_MISO, RFID_MOSI, RFID_SS_PIN);
  rfid.PCD_Init();
  delay(80);
  byte ver = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  hasRfid = (ver != 0x00 && ver != 0xFF);
  Serial.printf("[%s] RFID-RC522 Version: 0x%02X\n", hasRfid ? "OK" : "ERR", ver);

  // Load saved PIN & RFID cards
  loadSettingsFromPrefs();
  Serial.printf("[OK] Loaded %d authorized RFID cards | AuthMode=%d\n", cardCount, authMode);

  // Start Standalone Wi-Fi Hotspot (Access Point) + Captive Portal DNS
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  delay(200);
  IPAddress apIP = WiFi.softAPIP();

  dnsServer.start(DNS_PORT, "*", apIP);
  MDNS.begin(MDNS_HOST);
  setupWebRoutes();

  Serial.printf("[OK] Hotspot Ready! SSID: %s | PASS: %s\n", AP_SSID, AP_PASS);
  Serial.printf("[OK] Dashboard URL: http://%s  (or http://%s.local)\n", apIP.toString().c_str(), MDNS_HOST);
  addLog("INFO", "Hotspot ready: " + String(AP_SSID) + " (" + apIP.toString() + ")");

  beepShort(2000, 80);
  showTempLcd("AP:" + String(AP_SSID), apIP.toString(), 3500);
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();
  scanKeypad();
  handleRfidScan();

  unsigned long now = millis();

  if (enrollMode && (long)(now - enrollUntilMs) >= 0) {
    enrollMode = false;
    addLog("INFO", "Enroll mode timed out");
    lcdTempActive = false;
    updateLcdForState();
  }

  if (currentState == STATE_UNLOCKED && (long)(now - stateTimerMs) >= 0) {
    forceLock("Auto-relocked after 4s");
  } else if (currentState == STATE_WAIT_PIN && (long)(now - stateTimerMs) >= 0) {
    addLog("WARNING", "2FA PIN timeout for " + activeCardLabel);
    beepError();
    forceLock("");
    showTempLcd("PIN Timeout!", "Please Retry", 1800);
  } else if (currentState == STATE_LOCKOUT && (long)(now - stateTimerMs) >= 0) {
    failedAttempts = 0;
    alarmUntilMs = 0;
    buzzerStop();
    currentState = STATE_LOCKED;
    addLog("INFO", "30s Security lockout ended");
    lcdTempActive = false;
    updateLcdForState();
  }

  // Non-blocking security alarm siren
  if (alarmUntilMs > 0) {
    if ((long)(now - alarmUntilMs) >= 0) {
      alarmUntilMs = 0;
      buzzerStop();
      digitalWrite(LED_PIN, LOW);
    } else if (now - lastAlarmToggleMs >= 220) {
      lastAlarmToggleMs = now;
      alarmToneHigh = !alarmToneHigh;
      tone(BUZZER_PIN, alarmToneHigh ? 2600 : 1700);
      digitalWrite(LED_PIN, alarmToneHigh ? HIGH : LOW);
    }
  }

  if (now - lastLcdRefreshMs >= 300) {
    lastLcdRefreshMs = now;
    updateLcdForState();
  }
}
