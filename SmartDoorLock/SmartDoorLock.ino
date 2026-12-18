/*
 * Smart Door Lock System with Two-Factor Authentication, Security Alerts,
 * Bluetooth (BLE) Wi-Fi Provisioning & GitHub Releases Cloud OTA Updates
 *
 * Board FQBN (important for 2MB x 2 OTA slots):
 *   esp32:esp32:esp32:PartitionScheme=no_fs
 *
 * Features:
 *  - Two-Factor Authentication (Factor 1: RFID-RC522 + Factor 2: 4x4 Keypad PIN)
 *  - Safe 12V Solenoid Lock control via BC547 + 1k ohm + 12V Relay (max 4s pulse)
 *  - 16x2 I2C LCD real-time status, masked PIN entry & OTA progress bar
 *  - Buzzer audio feedback & 3-strike intruder alarm (30s lockout)
 *  - First-Time / On-Demand Bluetooth (BLE NimBLE) Wi-Fi Provisioning ("SmartDoorLock-Setup")
 *  - Cloud OTA Updates from GitHub Releases (version.json + HTTPS .bin with redirect support)
 *  - Local Wireless Web OTA (.bin upload) + Live Web Dashboard (http://<IP> & http://smartlock.local)
 *  - One-click New RFID Card Enrollment on Web Dashboard
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <Update.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <LiquidCrystal_I2C.h>
#include <NimBLEDevice.h>

// ===================== Firmware & OTA Defaults =================
#define FW_VERSION "1.1.0"

// Default GitHub Releases manifest URL (editable from Web Dashboard)
const char* DEFAULT_OTA_MANIFEST_URL =
  "https://raw.githubusercontent.com/ZAN-Tech-bd/Smart-Door-Lock-System-with-Two-Factor-Authentication-Security-Alerts/main/firmware/version.json";

// Pre-seeded Wi-Fi for dev convenience (set to "" for fresh factory BLE-only first boot,
// or click "Forget Wi-Fi (BLE Setup)" in the Dashboard / hold BOOT button 3s to test first boot!)
const char* DEFAULT_WIFI_SSID = "zantech";
const char* DEFAULT_WIFI_PASS = "88888888";
const char* MDNS_HOST         = "smartlock";

// ===================== BLE Provisioning UUIDs ==================
const char* BLE_DEVICE_NAME   = "SmartDoorLock-Setup";
const char* BLE_SERVICE_UUID  = "4fafc201-1fb5-459e-8fcc-c5c9c331914b";
const char* BLE_CHAR_CFG_UUID = "beb5483e-36e1-4688-b7f5-ea07361b26a8"; // Write: "SSID|PASS" or JSON
const char* BLE_CHAR_STS_UUID = "beb5483e-36e1-4688-b7f5-ea07361b26a9"; // Read/Notify status
const char* BLE_CHAR_SCN_UUID = "beb5483e-36e1-4688-b7f5-ea07361b26aa"; // Read nearby SSIDs

// ===================== Pin Configuration =======================
const int RELAY_PIN  = 26;
const int LED_PIN    = 2;
const int BUZZER_PIN = 15;
const int BOOT_BTN   = 0;  // Onboard BOOT button: hold 3s to enter BLE Wi-Fi Setup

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
const unsigned long UNLOCK_DURATION_MS  = 4000;
const unsigned long PIN_TIMEOUT_MS      = 20000;
const unsigned long LOCKOUT_DURATION_MS = 30000;
const unsigned long ALARM_DURATION_MS   = 10000;
const unsigned long KEY_DEBOUNCE_MS     = 50;
const int MAX_FAILED_ATTEMPTS           = 3;
const int MAX_CARDS                     = 10;
const int MAX_LOGS                      = 25;

// ===================== Hardware Objects ========================
MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);
LiquidCrystal_I2C* lcd = nullptr;
uint8_t lcdAddr = 0x27;
bool hasLcd = false;
bool hasRfid = false;

WebServer server(80);
Preferences prefs;

// ===================== BLE State ===============================
bool bleActive = false;
NimBLECharacteristic* pStatusChar = nullptr;
NimBLECharacteristic* pScanChar   = nullptr;
volatile bool bleCredsReceived = false;
String blePendingSsid = "";
String blePendingPass = "";
bool requestStartBle  = false;
bool requestForgetWifi = false;

// ===================== Wi-Fi & OTA State =======================
String savedSsid = "";
String savedPass = "";
bool wifiConnected = false;
bool webServerStarted = false;
unsigned long lastWifiCheckMs = 0;

String otaManifestUrl   = DEFAULT_OTA_MANIFEST_URL;
bool otaAutoUpdate      = false;
String otaRemoteVersion = "";
String otaRemoteBinUrl  = "";
String otaRemoteNotes   = "";
String otaStatusMsg     = "Not checked yet";
bool otaUpdateAvailable = false;
bool otaCheckRequested  = false;
bool otaInstallRequested = false;
bool bootOtaChecked     = false;
unsigned long bootMs    = 0;

// ===================== Lock & Security State ===================
enum LockState {
  STATE_LOCKED,
  STATE_WAIT_PIN,
  STATE_UNLOCKED,
  STATE_LOCKOUT
};

int authMode = 0; // 0 = 2FA (RFID+PIN), 1 = RFID Only, 2 = PIN Only
String correctPin = "1234";

struct CardEntry {
  String uid;
  String label;
};

CardEntry authorizedCards[MAX_CARDS];
int cardCount = 0;

struct LogEntry {
  unsigned long uptimeSec;
  String level;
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

bool lcdTempActive = false;
unsigned long lcdTempUntilMs = 0;
String lcdLastLine1 = "";
String lcdLastLine2 = "";
unsigned long lastLcdRefreshMs = 0;

bool keyState[4][4] = {{false}};
unsigned long lastKeyChangeMs[4][4] = {{0}};
unsigned long bootBtnDownMs = 0;

// Forward declarations
void startBleProvisioning();
void stopBleProvisioning();
void setupWebRoutes();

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

String extractJsonField(const String& json, const String& key) {
  String pattern = "\"" + key + "\"";
  int kpos = json.indexOf(pattern);
  if (kpos == -1) return "";
  int colon = json.indexOf(':', kpos + pattern.length());
  if (colon == -1) return "";
  int q1 = json.indexOf('"', colon + 1);
  if (q1 == -1) return "";
  int q2 = json.indexOf('"', q1 + 1);
  if (q2 == -1) return "";
  return json.substring(q1 + 1, q2);
}

int compareSemVer(const String& a, const String& b) {
  int aMaj = 0, aMin = 0, aPat = 0;
  int bMaj = 0, bMin = 0, bPat = 0;
  sscanf(a.c_str(), "%d.%d.%d", &aMaj, &aMin, &aPat);
  sscanf(b.c_str(), "%d.%d.%d", &bMaj, &bMin, &bPat);
  if (aMaj != bMaj) return (aMaj > bMaj) ? 1 : -1;
  if (aMin != bMin) return (aMin > bMin) ? 1 : -1;
  if (aPat != bPat) return (aPat > bPat) ? 1 : -1;
  return 0;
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

  if (bleActive) {
    writeLcd("BT WiFi Setup", "Pair:SmartLock");
    return;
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

void saveWifiToPrefs(const String& ssid, const String& pass) {
  savedSsid = ssid;
  savedPass = pass;
  prefs.putString("wifiSsid", savedSsid);
  prefs.putString("wifiPass", savedPass);
  prefs.putBool("wifiInit", true);
}

void loadSettingsFromPrefs() {
  prefs.begin("smartlock", false);
  correctPin     = prefs.getString("pin", "1234");
  authMode       = prefs.getInt("authMode", 0);
  otaManifestUrl = prefs.getString("otaUrl", DEFAULT_OTA_MANIFEST_URL);
  otaAutoUpdate  = prefs.getBool("otaAuto", false);

  bool wifiInit = prefs.getBool("wifiInit", false);
  if (!wifiInit) {
    savedSsid = DEFAULT_WIFI_SSID;
    savedPass = DEFAULT_WIFI_PASS;
    if (savedSsid.length() > 0) {
      saveWifiToPrefs(savedSsid, savedPass);
    }
  } else {
    savedSsid = prefs.getString("wifiSsid", "");
    savedPass = prefs.getString("wifiPass", "");
  }

  cardCount = prefs.getInt("cardCount", -1);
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

// ===================== BLE Wi-Fi Provisioning ==================
void notifyBleStatus(const String& status) {
  if (!bleActive || pStatusChar == nullptr) return;
  pStatusChar->setValue(status.c_str());
  pStatusChar->notify();
  Serial.println("[BLE STATUS] " + status);
}

class WifiConfigCallback : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo) override {
    (void)connInfo;
    std::string raw = pChar->getValue();
    if (raw.empty()) return;
    String payload = String(raw.c_str());
    payload.trim();

    String ssid = "";
    String pass = "";

    if (payload.startsWith("{")) {
      ssid = extractJsonField(payload, "ssid");
      pass = extractJsonField(payload, "pass");
    } else {
      // Supports "SSID|PASS" or "WIFI:SSID,PASS" or "SSID,PASS"
      if (payload.startsWith("WIFI:")) payload = payload.substring(5);
      int sep = payload.indexOf('|');
      if (sep == -1) sep = payload.indexOf(',');
      if (sep != -1) {
        ssid = payload.substring(0, sep);
        pass = payload.substring(sep + 1);
      } else {
        ssid = payload;
        pass = "";
      }
    }

    ssid.trim();
    if (ssid.length() > 0) {
      blePendingSsid = ssid;
      blePendingPass = pass;
      bleCredsReceived = true;
    }
  }
};

static WifiConfigCallback bleWifiCb;

String buildNearbyWifiList() {
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks(false, false, false, 200);
  String out = "";
  int added = 0;
  for (int i = 0; i < n && added < 10; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;
    if (out.indexOf(s + "\n") != -1) continue;
    out += s + "\n";
    added++;
  }
  WiFi.scanDelete();
  return out.length() ? out : "No networks found\n";
}

void startBleProvisioning() {
  if (bleActive) return;

  // Scan nearby Wi-Fi networks BEFORE turning on BLE radio
  String nearby = buildNearbyWifiList();

  Serial.println("[BLE] Starting Bluetooth Wi-Fi Setup: " + String(BLE_DEVICE_NAME));
  NimBLEDevice::init(BLE_DEVICE_NAME);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);

  NimBLEServer* pServer = NimBLEDevice::createServer();
  NimBLEService* pService = pServer->createService(BLE_SERVICE_UUID);

  NimBLECharacteristic* pCfgChar = pService->createCharacteristic(
    BLE_CHAR_CFG_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
  );
  pCfgChar->setCallbacks(&bleWifiCb);

  pStatusChar = pService->createCharacteristic(
    BLE_CHAR_STS_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY
  );
  pStatusChar->setValue("READY");

  pScanChar = pService->createCharacteristic(
    BLE_CHAR_SCN_UUID, NIMBLE_PROPERTY::READ
  );
  pScanChar->setValue(nearby.c_str());

  pService->start();

  NimBLEAdvertising* pAdv = NimBLEDevice::getAdvertising();
  pAdv->setName(BLE_DEVICE_NAME);
  pAdv->addServiceUUID(BLE_SERVICE_UUID);
  pAdv->start();

  bleActive = true;
  bleCredsReceived = false;
  addLog("INFO", "BLE Wi-Fi Setup active (" + String(BLE_DEVICE_NAME) + ")");
  beepShort(1800, 100);
  lcdTempActive = false;
  updateLcdForState();
}

void stopBleProvisioning() {
  if (!bleActive) return;
  bleActive = false;
  pStatusChar = nullptr;
  pScanChar = nullptr;
  NimBLEDevice::deinit(true);
  Serial.println("[BLE] Provisioning stopped (RAM freed)");
  lcdTempActive = false;
  updateLcdForState();
}

bool connectToWifi(const String& ssid, const String& pass, unsigned long timeoutMs = 12000) {
  if (ssid.length() == 0) return false;
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);
  delay(150);
  WiFi.begin(ssid.c_str(), pass.c_str());

  Serial.printf("Connecting to Wi-Fi '%s'...", ssid.c_str());
  writeLcd("Connecting WiFi", ssid);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
    Serial.print("[OK] Wi-Fi Connected! Dashboard URL: http://");
    Serial.println(WiFi.localIP());
    if (MDNS.begin(MDNS_HOST)) {
      Serial.printf("[OK] mDNS Active: http://%s.local\n", MDNS_HOST);
    }
    if (!webServerStarted) {
      setupWebRoutes();
      webServerStarted = true;
    }
    return true;
  }
  wifiConnected = false;
  return false;
}

void processBleCredentials() {
  if (!bleCredsReceived) return;
  bleCredsReceived = false;

  String ssid = blePendingSsid;
  String pass = blePendingPass;
  Serial.printf("[BLE] Received Wi-Fi SSID='%s'\n", ssid.c_str());
  notifyBleStatus("CONNECTING:" + ssid);

  if (connectToWifi(ssid, pass, 15000)) {
    saveWifiToPrefs(ssid, pass);
    String ip = WiFi.localIP().toString();
    notifyBleStatus("CONNECTED:" + ip);
    addLog("INFO", "Wi-Fi configured via BLE: " + ssid + " (" + ip + ")");
    beepSuccess();
    showTempLcd("WiFi Connected!", ip, 3500);
    delay(1500); // Give phone time to receive CONNECTED notification
    stopBleProvisioning();
  } else {
    notifyBleStatus("FAILED:Could not connect to " + ssid);
    addLog("WARNING", "BLE Wi-Fi connect failed for: " + ssid);
    beepError();
    showTempLcd("WiFi Failed!", "Retry via BT", 2500);
  }
}

// ===================== GitHub Releases Cloud OTA ===============
bool checkCloudOtaUpdate(bool allowAutoInstall = false) {
  if (!wifiConnected || otaManifestUrl.length() < 10) {
    otaStatusMsg = "Wi-Fi not connected or invalid URL";
    return false;
  }

  otaStatusMsg = "Checking GitHub Releases...";
  Serial.println("[OTA] Checking manifest: " + otaManifestUrl);

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(10000);

  if (!http.begin(client, otaManifestUrl)) {
    otaStatusMsg = "Failed to open manifest URL";
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    otaStatusMsg = "Manifest HTTP " + String(code) + " (publish firmware/version.json to GitHub)";
    Serial.println("[OTA] " + otaStatusMsg);
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  String ver   = extractJsonField(body, "version");
  String bin   = extractJsonField(body, "bin_url");
  String notes = extractJsonField(body, "notes");

  if (ver.length() == 0 || bin.length() == 0) {
    otaStatusMsg = "Invalid version.json format";
    return false;
  }

  otaRemoteVersion = ver;
  otaRemoteBinUrl  = bin;
  otaRemoteNotes   = notes;

  if (compareSemVer(ver, FW_VERSION) > 0) {
    otaUpdateAvailable = true;
    otaStatusMsg = "Update available: v" + ver + (notes.length() ? (" - " + notes) : "");
    addLog("INFO", "Cloud OTA update available: v" + ver);
    if (allowAutoInstall && otaAutoUpdate) {
      otaInstallRequested = true;
    }
  } else {
    otaUpdateAvailable = false;
    otaStatusMsg = "Up to date (v" + String(FW_VERSION) + " / Latest: v" + ver + ")";
  }
  Serial.println("[OTA] " + otaStatusMsg);
  return true;
}

void performCloudOtaInstall() {
  if (!wifiConnected || otaRemoteBinUrl.length() < 10) {
    otaStatusMsg = "No valid firmware URL to install";
    return;
  }

  // Safety first: ensure door stays LOCKED & silent during flash update
  digitalWrite(RELAY_PIN, LOW);
  buzzerStop();
  stopBleProvisioning();

  addLog("INFO", "Downloading Cloud OTA v" + otaRemoteVersion + "...");
  writeLcd("Cloud OTA v" + otaRemoteVersion, "Downloading...");

  WiFiClientSecure client;
  client.setInsecure();

  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  httpUpdate.rebootOnUpdate(true);
  httpUpdate.onProgress([](int cur, int total) {
    static int lastPct = -1;
    if (total > 0) {
      int pct = (cur * 100) / total;
      if (pct != lastPct && (pct % 5 == 0 || pct == 100)) {
        lastPct = pct;
        writeLcd("Cloud Updating..", "Progress: " + String(pct) + "%");
        Serial.printf("[OTA] %d%% (%d/%d)\n", pct, cur, total);
      }
    }
  });

  t_httpUpdate_return ret = httpUpdate.update(client, otaRemoteBinUrl);
  if (ret == HTTP_UPDATE_FAILED) {
    otaStatusMsg = "OTA Failed (" + String(httpUpdate.getLastError()) + "): " + httpUpdate.getLastErrorString();
    addLog("WARNING", otaStatusMsg);
    beepError();
    showTempLcd("OTA Failed!", "Check Logs", 3000);
  }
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
  if (!hasRfid || bleActive) return;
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
      addLog("INFO", "New RFID card captured for enrollment: " + uid);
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
  if (bleActive) {
    if (key == 'D') {
      beepShort(1500, 60);
      stopBleProvisioning();
    }
    return;
  }

  if (currentState == STATE_LOCKOUT || currentState == STATE_UNLOCKED) {
    if (currentState == STATE_LOCKOUT) beepShort(600, 80);
    return;
  }

  // Idle shortcuts when not in PIN-only mode
  if (currentState == STATE_LOCKED && authMode != 2) {
    if (key == 'A') {
      beepShort(1800, 45);
      showTempLcd(wifiConnected ? "WiFi IP:" : "WiFi Offline", wifiConnected ? WiFi.localIP().toString() : "Press B for BT", 4000);
    } else if (key == 'B') {
      startBleProvisioning();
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
<title>Smart Door Lock | 2FA + BLE + Cloud OTA</title>
<style>
  :root {
    --bg:#0b1120; --card:#111a2e; --border:#1e2d4d; --text:#e2e8f0; --muted:#94a3b8;
    --green:#10b981; --red:#ef4444; --amber:#f59e0b; --blue:#3b82f6; --purple:#8b5cf6;
  }
  * { box-sizing:border-box; margin:0; padding:0; font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif; }
  body { background:var(--bg); color:var(--text); min-height:100vh; padding:18px; }
  .wrap { max-width:980px; margin:0 auto; }
  header { display:flex; flex-wrap:wrap; justify-content:space-between; align-items:center; gap:12px; margin-bottom:18px; }
  h1 { font-size:1.3rem; font-weight:700; display:flex; align-items:center; gap:8px; flex-wrap:wrap; }
  .pill { font-size:.76rem; padding:4px 10px; border-radius:999px; background:#1e293b; color:var(--muted); border:1px solid var(--border); }
  .alert-banner { display:none; background:rgba(239,68,68,.16); border:1px solid var(--red); color:#fecaca; padding:14px 16px; border-radius:12px; margin-bottom:14px; justify-content:space-between; align-items:center; gap:12px; animation:pulse 1.5s infinite; }
  .alert-banner.show { display:flex; }
  .new-card-box { display:none; background:rgba(16,185,129,.12); border:1px solid var(--green); border-radius:12px; padding:14px 16px; margin-bottom:14px; }
  .new-card-box.show { display:block; }
  .enroll-banner { display:none; background:rgba(59,130,246,.14); border:1px solid var(--blue); border-radius:12px; padding:12px 16px; margin-bottom:14px; justify-content:space-between; align-items:center; gap:10px; }
  .enroll-banner.show { display:flex; }
  .ota-banner { display:none; background:rgba(139,92,246,.16); border:1px solid var(--purple); border-radius:12px; padding:12px 16px; margin-bottom:14px; justify-content:space-between; align-items:center; gap:10px; }
  .ota-banner.show { display:flex; }
  @keyframes pulse { 0%,100%{box-shadow:0 0 0 0 rgba(239,68,68,.35)} 50%{box-shadow:0 0 0 8px rgba(239,68,68,0)} }
  .grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(280px,1fr)); gap:14px; margin-bottom:14px; }
  .card { background:var(--card); border:1px solid var(--border); border-radius:14px; padding:16px; }
  .card h2 { font-size:.86rem; color:var(--muted); text-transform:uppercase; letter-spacing:.05em; margin-bottom:10px; }
  .status-big { font-size:1.55rem; font-weight:800; margin:6px 0; }
  .st-locked { color:var(--blue); }
  .st-unlocked { color:var(--green); }
  .st-pin { color:var(--amber); }
  .st-lockout { color:var(--red); }
  .meta { font-size:.83rem; color:var(--muted); line-height:1.6; }
  .btn-row { display:flex; flex-wrap:wrap; gap:8px; margin-top:10px; }
  button { cursor:pointer; border:none; border-radius:9px; padding:8px 13px; font-weight:600; font-size:.84rem; color:#fff; transition:.15s; }
  button:hover { opacity:.9; transform:translateY(-1px); }
  .b-green { background:var(--green); }
  .b-red { background:var(--red); }
  .b-blue { background:var(--blue); }
  .b-purple { background:var(--purple); }
  .b-amber { background:var(--amber); color:#111; }
  .b-gray { background:#334155; }
  input, select { background:#0f172a; border:1px solid var(--border); color:var(--text); border-radius:8px; padding:8px 10px; font-size:.84rem; width:100%; }
  .form-row { display:flex; gap:8px; margin-top:8px; align-items:center; }
  .card-item { display:flex; justify-content:space-between; align-items:center; padding:8px 10px; background:#0f172a; border:1px solid var(--border); border-radius:8px; margin-top:6px; font-size:.84rem; }
  .uid { font-family:ui-monospace,SFMono-Regular,Menlo,monospace; color:#93c5fd; font-weight:600; }
  .logs { max-height:240px; overflow-y:auto; display:flex; flex-direction:column; gap:6px; }
  .log { display:flex; align-items:center; gap:8px; font-size:.82rem; padding:7px 10px; background:#0f172a; border-radius:8px; border-left:3px solid var(--blue); }
  .log.GRANTED { border-left-color:var(--green); }
  .log.WARNING { border-left-color:var(--amber); }
  .log.ALERT { border-left-color:var(--red); background:rgba(239,68,68,.12); }
  .badge { font-size:.7rem; font-weight:700; padding:2px 6px; border-radius:5px; background:#1e293b; min-width:60px; text-align:center; }
  .toast { position:fixed; bottom:18px; right:18px; background:#1e293b; border:1px solid var(--blue); padding:10px 14px; border-radius:10px; font-size:.85rem; display:none; z-index:99; }
</style>
</head>
<body>
<div class="wrap">
  <header>
    <h1>Smart Door Lock <span class="pill" id="fwPill">v--</span></h1>
    <div id="netInfo" class="pill">Connecting...</div>
  </header>

  <div id="alertBanner" class="alert-banner">
    <div><strong>SECURITY ALERT:</strong> <span id="alertText"></span></div>
    <button class="b-amber" onclick="api('/api/clear-alert')">Clear &amp; Silence</button>
  </div>

  <div id="otaBanner" class="ota-banner">
    <div><strong>Cloud Update Available:</strong> <span id="otaBannerText"></span></div>
    <button class="b-purple" onclick="installCloudOta()">Install Update Now</button>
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

  <div class="grid">
    <div class="card">
      <h2>Cloud OTA Update (GitHub Releases)</h2>
      <div class="meta">
        Installed: <strong id="fwVer">--</strong><br>
        Status: <span id="otaStatus">--</span>
      </div>
      <div class="form-row" style="margin-top:8px;">
        <input id="otaUrl" placeholder="GitHub version.json URL">
        <button class="b-gray" onclick="saveOtaConfig()">Save</button>
      </div>
      <label class="meta" style="display:flex;align-items:center;gap:8px;margin-top:8px;cursor:pointer;">
        <input id="otaAuto" type="checkbox" style="width:auto;" onchange="saveOtaConfig()"> Auto-install new GitHub releases on boot
      </label>
      <div class="btn-row">
        <button class="b-purple" onclick="api('/api/ota/check')">Check GitHub Update</button>
        <button class="b-green" id="btnOtaInstall" style="display:none;" onclick="installCloudOta()">Install v<span id="otaRemoteVer"></span></button>
      </div>
      <div class="meta" style="margin-top:12px;">Or upload local compiled <code>.bin</code>:</div>
      <div class="form-row">
        <input id="binFile" type="file" accept=".bin">
        <button class="b-blue" onclick="uploadLocalBin()">Upload</button>
      </div>
    </div>

    <div class="card">
      <h2>Bluetooth (BLE) Wi-Fi Provisioning</h2>
      <div class="meta">
        Connected SSID: <strong id="wifiSsid">--</strong><br>
        BLE Name: <span class="uid">SmartDoorLock-Setup</span><br>
        Tip: Press <strong>B</strong> on keypad or hold <strong>BOOT</strong> 3s to start Bluetooth Wi-Fi Setup anytime.
      </div>
      <div class="btn-row" style="margin-top:12px;">
        <button class="b-blue" onclick="startBle()">Start BLE Wi-Fi Setup</button>
        <button class="b-red" onclick="forgetWifi()">Forget Wi-Fi (First-Boot BLE)</button>
      </div>
    </div>
  </div>
</div>
<div id="toast" class="toast"></div>

<script>
let lastScannedCache = '';
let pendingUidCache = '';
let otaUrlInit = false;

function toast(msg) {
  const t = document.getElementById('toast');
  t.textContent = msg; t.style.display = 'block';
  setTimeout(() => t.style.display = 'none', 2800);
}
async function api(url, body) {
  try {
    const opts = body ? { method:'POST', headers:{'Content-Type':'application/x-www-form-urlencoded'}, body } : { method:'POST' };
    const r = await fetch(url, opts);
    const j = await r.json();
    toast(j.msg || 'Done');
    setTimeout(refresh, 400);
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
function saveOtaConfig() {
  const url = document.getElementById('otaUrl').value.trim();
  const auto = document.getElementById('otaAuto').checked ? '1' : '0';
  api('/api/ota/config', 'url=' + encodeURIComponent(url) + '&auto=' + auto);
}
function installCloudOta() {
  if (!confirm('Download and flash new firmware from GitHub? ESP32 will reboot.')) return;
  api('/api/ota/install');
}
async function uploadLocalBin() {
  const f = document.getElementById('binFile').files[0];
  if (!f) return toast('Select a .bin file first');
  toast('Uploading firmware... Do not unplug ESP32');
  const fd = new FormData();
  fd.append('firmware', f);
  try {
    const r = await fetch('/api/ota/upload', { method:'POST', body:fd });
    const t = await r.text();
    toast(t || 'Update complete! Rebooting...');
  } catch (e) { toast('Rebooting after update...'); }
}
function startBle() {
  if (!confirm('Start Bluetooth Wi-Fi Setup? Pair with "SmartDoorLock-Setup" on your phone.')) return;
  api('/api/ble/start');
}
function forgetWifi() {
  if (!confirm('Forget saved Wi-Fi and enter Bluetooth Setup Mode?')) return;
  api('/api/wifi/forget');
}
async function refresh() {
  try {
    const r = await fetch('/api/status');
    const d = await r.json();
    document.getElementById('fwPill').textContent = 'v' + d.fwVersion;
    document.getElementById('fwVer').textContent = 'v' + d.fwVersion;
    document.getElementById('wifiSsid').textContent = d.ssid || 'None';
    document.getElementById('netInfo').textContent = d.ip + ' | RSSI ' + d.rssi + ' dBm | Up ' + d.uptime + 's';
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

    document.getElementById('otaStatus').textContent = d.otaStatus || '--';
    if (!otaUrlInit && document.activeElement.id !== 'otaUrl') {
      document.getElementById('otaUrl').value = d.otaUrl || '';
      document.getElementById('otaAuto').checked = !!d.otaAuto;
      otaUrlInit = true;
    }
    const ob = document.getElementById('otaBanner');
    const bi = document.getElementById('btnOtaInstall');
    if (d.otaAvailable) {
      ob.classList.add('show');
      document.getElementById('otaBannerText').textContent = 'v' + d.otaRemoteVer + ' (' + (d.otaNotes || 'New release') + ')';
      bi.style.display = 'inline-block';
      document.getElementById('otaRemoteVer').textContent = d.otaRemoteVer;
    } else {
      ob.classList.remove('show');
      bi.style.display = 'none';
    }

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
    String ip = wifiConnected ? WiFi.localIP().toString() : "0.0.0.0";
    long rssi = wifiConnected ? WiFi.RSSI() : 0;

    String json = "{";
    json += "\"fwVersion\":\"" + String(FW_VERSION) + "\",";
    json += "\"state\":\"" + stateName(currentState) + "\",";
    json += "\"remaining\":" + String(rem) + ",";
    json += "\"authMode\":" + String(authMode) + ",";
    json += "\"failedAttempts\":" + String(failedAttempts) + ",";
    json += "\"alertActive\":" + String(securityAlertActive ? "true" : "false") + ",";
    json += "\"alertMsg\":\"" + jsonEscape(activeAlertMessage) + "\",";
    json += "\"lastUid\":\"" + jsonEscape(lastScannedUid) + "\",";
    json += "\"pendingNewUid\":\"" + jsonEscape(pendingNewUid) + "\",";
    json += "\"enrollMode\":" + String(enrollMode ? "true" : "false") + ",";
    json += "\"bleActive\":" + String(bleActive ? "true" : "false") + ",";
    json += "\"ssid\":\"" + jsonEscape(savedSsid) + "\",";
    json += "\"ip\":\"" + ip + "\",";
    json += "\"rssi\":" + String(rssi) + ",";
    json += "\"uptime\":" + String(millis() / 1000) + ",";
    json += "\"hasRfid\":" + String(hasRfid ? "true" : "false") + ",";
    json += "\"hasLcd\":" + String(hasLcd ? "true" : "false") + ",";
    json += "\"otaUrl\":\"" + jsonEscape(otaManifestUrl) + "\",";
    json += "\"otaAuto\":" + String(otaAutoUpdate ? "true" : "false") + ",";
    json += "\"otaAvailable\":" + String(otaUpdateAvailable ? "true" : "false") + ",";
    json += "\"otaRemoteVer\":\"" + jsonEscape(otaRemoteVersion) + "\",";
    json += "\"otaNotes\":\"" + jsonEscape(otaRemoteNotes) + "\",";
    json += "\"otaStatus\":\"" + jsonEscape(otaStatusMsg) + "\",";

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
      addLog("INFO", "Keypad PIN updated via Web Dashboard");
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

  // Cloud OTA routes
  server.on("/api/ota/config", HTTP_POST, []() {
    String url = server.arg("url");
    url.trim();
    if (url.startsWith("http")) {
      otaManifestUrl = url;
      prefs.putString("otaUrl", otaManifestUrl);
    }
    otaAutoUpdate = (server.arg("auto") == "1");
    prefs.putBool("otaAuto", otaAutoUpdate);
    addLog("INFO", "OTA config saved (auto=" + String(otaAutoUpdate ? "ON" : "OFF") + ")");
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"OTA settings saved\"}");
  });

  server.on("/api/ota/check", HTTP_POST, []() {
    otaCheckRequested = true;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Checking GitHub Releases...\"}");
  });

  server.on("/api/ota/install", HTTP_POST, []() {
    if (!otaUpdateAvailable || otaRemoteBinUrl.length() < 10) {
      server.send(400, "application/json", "{\"ok\":false,\"msg\":\"No update available to install\"}");
      return;
    }
    otaInstallRequested = true;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Starting Cloud OTA update...\"}");
  });

  // Local Web OTA (.bin upload)
  server.on("/api/ota/upload", HTTP_POST,
    []() {
      bool ok = !Update.hasError();
      server.send(200, "text/plain", ok ? "Firmware updated! Rebooting..." : "Update failed!");
      if (ok) { delay(400); ESP.restart(); }
    },
    []() {
      HTTPUpload& upload = server.upload();
      if (upload.status == UPLOAD_FILE_START) {
        digitalWrite(RELAY_PIN, LOW);
        buzzerStop();
        writeLcd("Local OTA Flash", "Uploading...");
        Serial.printf("[WebOTA] Start: %s\n", upload.filename.c_str());
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
      } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) Update.printError(Serial);
      } else if (upload.status == UPLOAD_FILE_END) {
        if (Update.end(true)) {
          writeLcd("OTA Success!", "Rebooting...");
          Serial.printf("[WebOTA] Success: %u bytes\n", upload.totalSize);
        } else {
          Update.printError(Serial);
        }
      }
    }
  );

  // BLE Wi-Fi Setup controls
  server.on("/api/ble/start", HTTP_POST, []() {
    requestStartBle = true;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Starting Bluetooth Setup: SmartDoorLock-Setup\"}");
  });

  server.on("/api/wifi/forget", HTTP_POST, []() {
    requestForgetWifi = true;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Wi-Fi forgotten! Entering Bluetooth Setup...\"}");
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

  pinMode(BOOT_BTN, INPUT_PULLUP);

  Serial.begin(115200);
  delay(500);
  bootMs = millis();

  Serial.println("\n====================================================");
  Serial.printf("  Smart Door Lock v%s | 2FA + BLE + Cloud OTA\n", FW_VERSION);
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
    writeLcd("Smart Door Lock", "Booting v" + String(FW_VERSION));
    Serial.printf("[OK] I2C LCD detected at 0x%02X\n", lcdAddr);
  }

  // RFID-RC522
  SPI.begin(RFID_SCK, RFID_MISO, RFID_MOSI, RFID_SS_PIN);
  rfid.PCD_Init();
  delay(80);
  byte ver = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  hasRfid = (ver != 0x00 && ver != 0xFF);
  Serial.printf("[%s] RFID-RC522 Version: 0x%02X\n", hasRfid ? "OK" : "ERR", ver);

  // Load saved NVS settings (Wi-Fi, PIN, Cards, OTA URL)
  loadSettingsFromPrefs();
  Serial.printf("[OK] Loaded %d RFID cards | Saved Wi-Fi: '%s'\n", cardCount, savedSsid.c_str());

  // Connect to saved Wi-Fi OR immediately start BLE Provisioning!
  if (savedSsid.length() > 0 && connectToWifi(savedSsid, savedPass, 12000)) {
    showTempLcd("WiFi Connected!", WiFi.localIP().toString(), 3500);
    addLog("INFO", "Booted v" + String(FW_VERSION) + " | WiFi: " + WiFi.localIP().toString());
    beepShort(2000, 80);
  } else {
    Serial.println("[INFO] No Wi-Fi connected -> Starting Bluetooth (BLE) Setup Mode...");
    startBleProvisioning();
  }
}

void loop() {
  if (webServerStarted && wifiConnected) {
    server.handleClient();
  }

  // Handle deferred BLE & Wi-Fi actions safely in main loop
  if (requestForgetWifi) {
    requestForgetWifi = false;
    saveWifiToPrefs("", "");
    WiFi.disconnect(true, true);
    wifiConnected = false;
    startBleProvisioning();
  }
  if (requestStartBle) {
    requestStartBle = false;
    startBleProvisioning();
  }
  processBleCredentials();

  // Hold onboard BOOT button for 3 seconds to enter BLE Wi-Fi Setup
  if (digitalRead(BOOT_BTN) == LOW) {
    if (bootBtnDownMs == 0) bootBtnDownMs = millis();
    else if (millis() - bootBtnDownMs >= 3000 && !bleActive) {
      bootBtnDownMs = 0;
      startBleProvisioning();
    }
  } else {
    bootBtnDownMs = 0;
  }

  // Cloud OTA tasks (run outside web request handler)
  if (otaCheckRequested) {
    otaCheckRequested = false;
    checkCloudOtaUpdate(false);
  }
  if (otaInstallRequested) {
    otaInstallRequested = false;
    performCloudOtaInstall();
  }
  // Auto-check GitHub Releases once 15s after boot if Wi-Fi is connected
  if (!bootOtaChecked && wifiConnected && !bleActive && (millis() - bootMs > 15000)) {
    bootOtaChecked = true;
    checkCloudOtaUpdate(true);
  }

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

  // Non-blocking siren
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

  // Reconnect Wi-Fi in background when not in BLE Setup mode
  if (!bleActive && savedSsid.length() > 0 && (now - lastWifiCheckMs >= 6000)) {
    lastWifiCheckMs = now;
    bool nowConn = (WiFi.status() == WL_CONNECTED);
    if (nowConn && !wifiConnected) {
      wifiConnected = true;
      MDNS.begin(MDNS_HOST);
      if (!webServerStarted) { setupWebRoutes(); webServerStarted = true; }
      addLog("INFO", "WiFi reconnected: " + WiFi.localIP().toString());
    } else if (!nowConn && wifiConnected) {
      wifiConnected = false;
      addLog("WARNING", "WiFi disconnected - reconnecting...");
      WiFi.reconnect();
    }
  }
}
