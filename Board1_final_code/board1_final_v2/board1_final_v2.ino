// Board 1 — Final v2
// Added: 12V outdoor LED via MOSFET on GPIO 16
//        NTP time sync for automatic night mode
//        App control: auto / on / off modes
// ─────────────────────────────────────────────
// MQTT additions:
//   home/room/status now includes outdoorLed, outdoorLedMode
//   home/room/control accepts {"outdoorLed":"auto"/"on"/"off"}
//
// PIN ASSIGNMENTS (complete):
//   RFID SS=21 SCK=25 MOSI=26 MISO=32 RST=33
//   Servo=13  Buzzer=17  PIR=14
//   DHT22=5   Fan=18    LDR=35   LED(room)=19
//   Outdoor LED MOSFET gate → GPIO 16
//   (MOSFET drain → LED-, LED+ → 12V, source → GND)
#include <SPI.h>
#include <MFRC522.h>
#include <ESP32Servo.h>
#include <DHT.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <time.h>
// ── WiFi + MQTT ───────────────────────────────────────────────────────────────
const char* WIFI_SSID   = "CHAKRI";
const char* WIFI_PASS   = "Chakri@1436";
const char* MQTT_BROKER = "2969d736eeff49acab56cfd92850d501.s1.eu.hivemq.cloud";
const char* MQTT_USER   = "Chakri";
const char* MQTT_PASS   = "Kohli#18";
const int   MQTT_PORT   = 8883;
const char* CLIENT_ID   = "esp32-board1";
const char* TOPIC_ROOM_STATUS  = "home/room/status";
const char* TOPIC_SEC_STATUS   = "home/security/status";
const char* TOPIC_ROOM_CONTROL = "home/room/control";
const char* TOPIC_PIN_INPUT    = "home/security/pin";
const char* TOPIC_PIN_RESULT   = "home/security/pinResult";
// ── PIN config ────────────────────────────────────────────────────────────────
const char* DOOR_PIN      = "1234";
#define PIN_MAX_ATTEMPTS   3
#define PIN_LOCKOUT_MS     30000
// ── Hardware pins ─────────────────────────────────────────────────────────────
#define SS_PIN          21
#define RST_PIN         33
#define SCK_PIN         25
#define MOSI_PIN        26
#define MISO_PIN        32
#define SERVO_PIN       13
#define BUZZER_PIN      17
#define PIR_PIN         14
#define DHT_PIN         5
#define FAN_PIN         18
#define LDR_PIN         35
#define LED_PIN         19
#define OUTDOOR_LED_PIN 16   // MOSFET gate → switches 12V LED module
// ── Outdoor light timing ──────────────────────────────────────────────────────
#define NIGHT_START_HOUR  18   // 6:00 PM → LED turns ON
#define NIGHT_END_HOUR    6    // 6:00 AM → LED turns OFF
#define OUTDOOR_CHECK_MS  60000  // check time every 60 seconds
// ── DHT + LEDC ────────────────────────────────────────────────────────────────
#define DHT_TYPE DHT22
DHT dht(DHT_PIN, DHT_TYPE);
#define LEDC_FREQ  25000
#define LEDC_RES   8
// ── Authorized UIDs ───────────────────────────────────────────────────────────
const byte NUM_AUTHORIZED = 2;
const byte AUTHORIZED_UIDS[NUM_AUTHORIZED][4] = {
  {0x13, 0x96, 0x22, 0x27},
  {0x3B, 0x63, 0x6A, 0x05}
};
// ── Timing ────────────────────────────────────────────────────────────────────
#define UNLOCK_DURATION_MS    5000
#define LOCKOUT_DURATION_MS   30000
#define FAIL_WINDOW_MS        120000
#define MAX_FAIL_ATTEMPTS     3
#define INTRUSION_GRACE_MS    10000
#define PIR_REARM_DELAY_MS    5000
#define OCCUPANCY_TIMEOUT_MS  30000
#define ENV_READ_INTERVAL_MS  3000
#define MQTT_PUBLISH_MS       3000
#define SERVO_LOCKED_DEG    0
#define SERVO_UNLOCKED_DEG  90
#define LDR_BRIGHT_THRESHOLD  1000
#define LDR_DARK_THRESHOLD    3000
#define TEMP_LOW   25.0
#define TEMP_MED   28.0
#define TEMP_HIGH  32.0
#define TEMP_MAX   35.0
#define FAN_MIN_PWM 120
#define INTRUSION_NONE   0
#define INTRUSION_LEVEL1 1
#define INTRUSION_LEVEL2 2
// ── Objects ───────────────────────────────────────────────────────────────────
MFRC522          rfid(SS_PIN, RST_PIN);
Servo            doorServo;
WiFiClientSecure espClient;
PubSubClient     mqtt(espClient);
// ── Access control ────────────────────────────────────────────────────────────
int           failCount        = 0;
unsigned long firstFailTime    = 0;
unsigned long lockoutStartTime = 0;
unsigned long unlockStartTime  = 0;
bool          inLockout        = false;
bool          doorUnlocked     = false;
String        lastUID          = "none";
// ── PIN state ─────────────────────────────────────────────────────────────────
int           pinFailCount     = 0;
unsigned long pinFirstFailTime = 0;
unsigned long pinLockoutStart  = 0;
bool          pinLocked        = false;
// ── Intrusion ─────────────────────────────────────────────────────────────────
int           intrusionState    = INTRUSION_NONE;
unsigned long level1StartTime   = 0;
unsigned long alertClearTime    = 0;
bool          pirEnabled        = true;
bool          pirManualDisabled = false;
// ── Occupancy + environment ───────────────────────────────────────────────────
bool          roomOccupied    = false;
unsigned long lastMotionTime  = 0;
unsigned long lastEnvRead     = 0;
unsigned long lastMqttPublish = 0;
// ── Manual control ────────────────────────────────────────────────────────────
bool  fanManual      = false;
int   fanManualDuty  = 0;
bool  ledManual      = false;
int   ledManualDuty  = 0;
// ── Sensor cache ──────────────────────────────────────────────────────────────
float lastTemp    = 0;
float lastHum     = 0;
int   lastLdr     = 0;
int   lastFanDuty = 0;
int   lastLedDuty = 0;
// ── Outdoor light state ───────────────────────────────────────────────────────
bool          outdoorLedOn       = false;
String        outdoorLedMode     = "auto";  // "auto", "on", "off"
unsigned long lastOutdoorCheck   = 0;
bool          timeSynced         = false;
// ── Deferred flags ────────────────────────────────────────────────────────────
bool pendingBuzz       = false;
int  pendingBuzzCount  = 0;
bool pendingSecPublish = false;
bool pendingEnvUpdate  = false;
// ═══════════════════════════════════════════════════════════
// NTP SYNC
// ═══════════════════════════════════════════════════════════
void syncNTP() {
  Serial.print("[NTP] Syncing time...");
  configTime(19800, 0, "time.google.com", "pool.ntp.org"); // IST = UTC+5:30
  struct tm t;
  int attempts = 0;
  while (!getLocalTime(&t) && attempts < 10) {
    delay(1000); Serial.print(".");
    attempts++;
  }
  if (getLocalTime(&t)) {
    timeSynced = true;
    Serial.println();
    Serial.printf("[NTP] Synced: %02d:%02d:%02d IST\n",
                  t.tm_hour, t.tm_min, t.tm_sec);
  } else {
    Serial.println("\n[NTP] Sync failed — outdoor light auto mode unavailable");
  }
}
int getCurrentHour() {
  if (!timeSynced) return -1;
  struct tm t;
  if (!getLocalTime(&t)) return -1;
  return t.tm_hour;
}
// ═══════════════════════════════════════════════════════════
// OUTDOOR LED CONTROL
// ═══════════════════════════════════════════════════════════
void updateOutdoorLED() {
  if (outdoorLedMode == "on") {
    digitalWrite(OUTDOOR_LED_PIN, HIGH);
    outdoorLedOn = true;
    Serial.println("[OUTDOOR] LED ON (manual)");
  } else if (outdoorLedMode == "off") {
    digitalWrite(OUTDOOR_LED_PIN, LOW);
    outdoorLedOn = false;
    Serial.println("[OUTDOOR] LED OFF (manual)");
  } else {
    // Auto mode — use time of day
    int hour = getCurrentHour();
    if (hour < 0) {
      // No NTP sync — default to off
      digitalWrite(OUTDOOR_LED_PIN, LOW);
      outdoorLedOn = false;
      Serial.println("[OUTDOOR] Auto — no time sync, LED OFF");
      return;
    }
    // Night = 6PM (18) to 6AM (6)
    bool isNight = (hour >= NIGHT_START_HOUR || hour < NIGHT_END_HOUR);
    digitalWrite(OUTDOOR_LED_PIN, isNight ? HIGH : LOW);
    bool wasOn = outdoorLedOn;
    outdoorLedOn = isNight;
    // Only print when state changes
    if (outdoorLedOn != wasOn) {
      Serial.print("[OUTDOOR] Auto — ");
      Serial.printf("Hour:%02d → LED %s\n", hour, isNight ? "ON (night)" : "OFF (day)");
    }
  }
}
// ═══════════════════════════════════════════════════════════
// BUZZER
// ═══════════════════════════════════════════════════════════
void buzzShort(int count) {
  for (int i = 0; i < count; i++) {
    digitalWrite(BUZZER_PIN, HIGH); delay(150);
    digitalWrite(BUZZER_PIN, LOW);  delay(150);
  }
}
void buzzerOn()  { digitalWrite(BUZZER_PIN, HIGH); }
void buzzerOff() { digitalWrite(BUZZER_PIN, LOW);  }
// ═══════════════════════════════════════════════════════════
// SERVO
// ═══════════════════════════════════════════════════════════
void unlockDoor() {
  doorServo.write(SERVO_UNLOCKED_DEG);
  doorUnlocked    = true;
  unlockStartTime = millis();
  Serial.println("[ACCESS] GRANTED — door unlocked for 5 seconds");
  pendingSecPublish = true;
}
void lockDoor() {
  doorServo.write(SERVO_LOCKED_DEG);
  doorUnlocked = false;
  Serial.println("[ACCESS] Door relocked");
  pendingSecPublish = true;
}
// ═══════════════════════════════════════════════════════════
// PWM
// ═══════════════════════════════════════════════════════════
void setFan(int duty) {
  if (duty > 0 && duty < FAN_MIN_PWM) duty = 0;
  ledcWrite(FAN_PIN, duty);
  lastFanDuty = duty;
}
void setLED(int duty) {
  ledcWrite(LED_PIN, duty);
  lastLedDuty = duty;
}
int tempToFanPWM(float temp) {
  if (temp < TEMP_LOW)  return 0;
  if (temp < TEMP_MED)  return 130;
  if (temp < TEMP_HIGH) return 178;
  if (temp < TEMP_MAX)  return 204;
  return 255;
}
int ldrToLedPWM(int ldrVal) {
  if (ldrVal < LDR_BRIGHT_THRESHOLD) return 255;
  if (ldrVal > LDR_DARK_THRESHOLD)   return 0;
  return map(ldrVal, LDR_BRIGHT_THRESHOLD, LDR_DARK_THRESHOLD, 255, 0);
}
// ═══════════════════════════════════════════════════════════
// OCCUPANCY
// ═══════════════════════════════════════════════════════════
void setOccupied() {
  if (!roomOccupied) {
    roomOccupied = true;
    Serial.println("[ENV] Room OCCUPIED");
  }
  lastMotionTime = millis();
}
void setEmpty() {
  roomOccupied = false;
  setFan(0); setLED(0);
  Serial.println("[ENV] Room EMPTY — fan off, LED off");
}
// ═══════════════════════════════════════════════════════════
// ENVIRONMENT UPDATE
// ═══════════════════════════════════════════════════════════
void updateEnvironment() {
  float temp = dht.readTemperature();
  float hum  = dht.readHumidity();
  int   ldr  = analogRead(LDR_PIN);
  if (!isnan(temp) && !isnan(hum)) {
    lastTemp = temp; lastHum = hum; lastLdr = ldr;
  }
  if (!roomOccupied) { setFan(0); setLED(0); return; }
  if (isnan(temp) || isnan(hum)) {
    Serial.println("[ENV] DHT22 read failed"); return;
  }
  if (!fanManual) setFan(tempToFanPWM(temp));
  else            setFan(fanManualDuty);
  if (!ledManual) setLED(ldrToLedPWM(ldr));
  else            setLED(ledManualDuty);
  Serial.print("[ENV] Temp:"); Serial.print(temp, 1);
  Serial.print(" Hum:");       Serial.print(hum, 1);
  Serial.print(" Fan:");       Serial.print((lastFanDuty * 100) / 255);
  Serial.print("% LDR:");     Serial.print(ldr);
  Serial.print(" LED:");       Serial.print((lastLedDuty * 100) / 255);
  Serial.println("%");
}
// ═══════════════════════════════════════════════════════════
// UID HELPERS
// ═══════════════════════════════════════════════════════════
String getUIDString() {
  String uid = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(rfid.uid.uidByte[i], HEX);
    if (i < rfid.uid.size - 1) uid += " ";
  }
  uid.toUpperCase();
  return uid;
}
bool isAuthorized() {
  if (rfid.uid.size != 4) return false;
  for (byte card = 0; card < NUM_AUTHORIZED; card++) {
    bool match = true;
    for (byte b = 0; b < 4; b++) {
      if (rfid.uid.uidByte[b] != AUTHORIZED_UIDS[card][b]) { match = false; break; }
    }
    if (match) return true;
  }
  return false;
}
// ═══════════════════════════════════════════════════════════
// ALERT CLEAR
// ═══════════════════════════════════════════════════════════
void clearAlert() {
  intrusionState = INTRUSION_NONE;
  buzzerOff();
  alertClearTime = millis();
  if (!pirManualDisabled) pirEnabled = false;
  Serial.println("[INTRUSION] Alert cleared");
  pendingSecPublish = true;
}
// ═══════════════════════════════════════════════════════════
// RFID FAILED ATTEMPT
// ═══════════════════════════════════════════════════════════
void handleFailedAttempt() {
  unsigned long now = millis();
  if (failCount > 0 && (now - firstFailTime > FAIL_WINDOW_MS)) {
    failCount = 0; firstFailTime = now;
  }
  if (failCount == 0) firstFailTime = now;
  failCount++;
  Serial.print("[SECURITY] Unauthorized attempt ");
  Serial.print(failCount); Serial.print("/"); Serial.println(MAX_FAIL_ATTEMPTS);
  if (failCount >= MAX_FAIL_ATTEMPTS) {
    Serial.println("[SECURITY] *** RFID LOCKOUT ***");
    buzzerOn();
    inLockout = true; lockoutStartTime = now; failCount = 0;
    intrusionState = INTRUSION_NONE;
    pendingSecPublish = true;
  } else {
    buzzShort(3);
  }
}
// ═══════════════════════════════════════════════════════════
// PIN HANDLER
// ═══════════════════════════════════════════════════════════
void handlePINAttempt(String pin) {
  unsigned long now = millis();
  if (pinLocked) {
    if (now - pinLockoutStart >= PIN_LOCKOUT_MS) {
      pinLocked = false; pinFailCount = 0;
      Serial.println("[PIN] Lockout expired");
    } else {
      unsigned long rem = (PIN_LOCKOUT_MS - (now - pinLockoutStart)) / 1000;
      Serial.print("[PIN] Locked — "); Serial.print(rem); Serial.println("s remaining");
      StaticJsonDocument<64> doc;
      doc["result"] = "locked"; doc["remaining"] = rem;
      char buf[64]; serializeJson(doc, buf);
      mqtt.publish(TOPIC_PIN_RESULT, buf);
      return;
    }
  }
  Serial.print("[PIN] Attempt: "); Serial.println(pin);
  if (pin == String(DOOR_PIN)) {
    pinFailCount = 0;
    Serial.println("[PIN] CORRECT — door unlocked");
    if (intrusionState != INTRUSION_NONE) {
      clearAlert();
      Serial.println("[INTRUSION] Cancelled by PIN");
    }
    setOccupied();
    unlockDoor();
    updateEnvironment();
    pendingBuzz = true; pendingBuzzCount = 1;
    StaticJsonDocument<64> doc;
    doc["result"] = "granted";
    char buf[64]; serializeJson(doc, buf);
    mqtt.publish(TOPIC_PIN_RESULT, buf);
  } else {
    if (pinFailCount == 0) pinFirstFailTime = now;
    pinFailCount++;
    Serial.print("[PIN] WRONG "); Serial.print(pinFailCount);
    Serial.print("/"); Serial.println(PIN_MAX_ATTEMPTS);
    if (pinFailCount >= PIN_MAX_ATTEMPTS) {
      pinLocked = true; pinLockoutStart = now; pinFailCount = 0;
      Serial.println("[PIN] *** LOCKOUT ***");
      buzzerOn();
      StaticJsonDocument<64> doc;
      doc["result"] = "lockout";
      char buf[64]; serializeJson(doc, buf);
      mqtt.publish(TOPIC_PIN_RESULT, buf);
    } else {
      buzzShort(2);
      StaticJsonDocument<64> doc;
      doc["result"]    = "denied";
      doc["attempts"]  = pinFailCount;
      doc["remaining"] = PIN_MAX_ATTEMPTS - pinFailCount;
      char buf[64]; serializeJson(doc, buf);
      mqtt.publish(TOPIC_PIN_RESULT, buf);
    }
  }
}
// ═══════════════════════════════════════════════════════════
// MQTT PUBLISH
// ═══════════════════════════════════════════════════════════
void publishRoomStatus() {
  if (!mqtt.connected()) return;
  StaticJsonDocument<320> doc;
  doc["temp"]           = lastTemp;
  doc["hum"]            = lastHum;
  doc["fan"]            = (lastFanDuty * 100) / 255;
  doc["ldr"]            = lastLdr;
  doc["led"]            = (lastLedDuty * 100) / 255;
  doc["occupied"]       = roomOccupied;
  doc["door"]           = doorUnlocked ? "unlocked" : "locked";
  doc["intrusion"]      = intrusionState;
  doc["fanMode"]        = fanManual ? "manual" : "auto";
  doc["ledMode"]        = ledManual ? "manual" : "auto";
  doc["pirEnabled"]     = pirEnabled;
  doc["pinLocked"]      = pinLocked;
  doc["outdoorLed"]     = outdoorLedOn;
  doc["outdoorLedMode"] = outdoorLedMode;
  // Add current hour for dashboard display
  int hr = getCurrentHour();
  if (hr >= 0) doc["hour"] = hr;
  char buf[320];
  serializeJson(doc, buf);
  mqtt.publish(TOPIC_ROOM_STATUS, buf);
}
void publishSecurityStatus() {
  if (!mqtt.connected()) return;
  StaticJsonDocument<128> doc;
  doc["door"]      = doorUnlocked ? "unlocked" : "locked";
  doc["intrusion"] = intrusionState;
  doc["lockout"]   = inLockout;
  doc["lastUID"]   = lastUID;
  doc["pinLocked"] = pinLocked;
  char buf[128];
  serializeJson(doc, buf);
  mqtt.publish(TOPIC_SEC_STATUS, buf);
}
// ═══════════════════════════════════════════════════════════
// MQTT CALLBACK
// ═══════════════════════════════════════════════════════════
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  Serial.print("[MQTT] Received: "); Serial.println(msg);
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, msg) != DeserializationError::Ok) {
    Serial.println("[MQTT] JSON parse failed"); return;
  }
  String t = String(topic);
  // PIN topic
  if (t == TOPIC_PIN_INPUT) {
    if (doc.containsKey("pin")) handlePINAttempt(doc["pin"].as<String>());
    return;
  }
  // Room control topic
  if (t == TOPIC_ROOM_CONTROL) {
    if (doc.containsKey("fanMode")) {
      String mode = doc["fanMode"].as<String>();
      if (mode == "manual") {
        fanManual     = true;
        fanManualDuty = map(doc["fanSpeed"] | 0, 0, 100, 0, 255);
        Serial.print("[CTRL] Fan manual: "); Serial.println(doc["fanSpeed"] | 0);
      } else {
        fanManual = false;
        Serial.println("[CTRL] Fan → auto");
      }
      pendingEnvUpdate = true;
    }
    if (doc.containsKey("ledMode")) {
      String mode = doc["ledMode"].as<String>();
      if (mode == "manual") {
        ledManual     = true;
        ledManualDuty = map(doc["ledBrightness"] | 0, 0, 100, 0, 255);
        Serial.print("[CTRL] LED manual: "); Serial.println(doc["ledBrightness"] | 0);
      } else {
        ledManual = false;
        Serial.println("[CTRL] LED → auto");
      }
      pendingEnvUpdate = true;
    }
    if (doc["unlock"] == true) {
      Serial.println("[CTRL] Remote unlock");
      setOccupied(); unlockDoor();
      pendingBuzz = true; pendingBuzzCount = 1;
      pendingEnvUpdate = true;
    }
    if (doc["resetAlert"] == true) {
      clearAlert();
      Serial.println("[CTRL] Alert reset");
    }
    if (doc.containsKey("pirEnable")) {
      bool val          = doc["pirEnable"].as<bool>();
      pirEnabled        = val;
      pirManualDisabled = !val;
      Serial.print("[CTRL] PIR "); Serial.println(val ? "enabled" : "disabled");
      if (!val) { intrusionState = INTRUSION_NONE; buzzerOff(); }
    }
    // Outdoor LED control
    if (doc.containsKey("outdoorLed")) {
      outdoorLedMode = doc["outdoorLed"].as<String>();
      Serial.print("[CTRL] Outdoor LED mode: "); Serial.println(outdoorLedMode);
      updateOutdoorLED();  // apply immediately
    }
  }
}
// ═══════════════════════════════════════════════════════════
// WiFi + MQTT CONNECT
// ═══════════════════════════════════════════════════════════
void connectWiFi() {
  Serial.print("[WiFi] Connecting to "); Serial.println(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.println();
  Serial.print("[WiFi] IP: "); Serial.println(WiFi.localIP());
}
void connectMQTT() {
  espClient.setInsecure();
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(mqttCallback);
  mqtt.setBufferSize(512);
  Serial.print("[MQTT] Connecting...");
  while (!mqtt.connected()) {
    if (mqtt.connect(CLIENT_ID, MQTT_USER, MQTT_PASS)) {
      Serial.println(" connected");
      mqtt.subscribe(TOPIC_ROOM_CONTROL);
      mqtt.subscribe(TOPIC_PIN_INPUT);
    } else {
      Serial.print(" failed rc="); Serial.print(mqtt.state());
      Serial.println(" retry 2s"); delay(2000);
    }
  }
}
// ═══════════════════════════════════════════════════════════
// SETUP
// ═══════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  delay(500);
  pinMode(BUZZER_PIN,      OUTPUT); buzzerOff();
  pinMode(PIR_PIN,         INPUT);
  pinMode(OUTDOOR_LED_PIN, OUTPUT);
  digitalWrite(OUTDOOR_LED_PIN, LOW);  // outdoor LED off on boot
  SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, SS_PIN);
  rfid.PCD_Init();
  delay(100);
  doorServo.attach(SERVO_PIN, 500, 2400);
  lockDoor();
  delay(300);
  dht.begin();
  ledcAttach(FAN_PIN, LEDC_FREQ, LEDC_RES); ledcWrite(FAN_PIN, 0);
  ledcAttach(LED_PIN, LEDC_FREQ, LEDC_RES); ledcWrite(LED_PIN, 0);
  connectWiFi();
  syncNTP();       // sync real IST time
  connectMQTT();
  // Apply outdoor LED state based on current time immediately
  updateOutdoorLED();
  Serial.println("============================================");
  Serial.println("  Board 1 — Final v2");
  Serial.println("============================================");
  Serial.println("Authorized RFID: 13 96 22 27 | 3B 63 6A 05");
  Serial.print  ("Door PIN       : "); Serial.println(DOOR_PIN);
  Serial.println("Outdoor LED    : GPIO 16 via IRLZ44N MOSFET");
  Serial.println("Night mode     : 6PM-6AM auto ON");
  Serial.println("Waiting 2s for PIR to settle...");
  delay(2000);
  Serial.println("[PIR] Active");
  Serial.println("--------------------------------------------");
}
// ═══════════════════════════════════════════════════════════
// MAIN LOOP
// ═══════════════════════════════════════════════════════════
void loop() {
  unsigned long now = millis();
  if (WiFi.status() != WL_CONNECTED) { connectWiFi(); syncNTP(); return; }
  if (!mqtt.connected())              { connectMQTT(); return; }
  mqtt.loop();
  now = millis();  // FIX: refresh time after MQTT callbacks update unlock/lockout timers
  // ── Deferred actions ──────────────────────────────────────────────────────
  if (pendingBuzz) {
    pendingBuzz = false;
    buzzShort(pendingBuzzCount);
  }
  if (pendingEnvUpdate) {
    pendingEnvUpdate = false;
    updateEnvironment();
  }
  if (pendingSecPublish) {
    pendingSecPublish = false;
    publishSecurityStatus();
  }
  // ── Outdoor LED — check every 60 seconds in auto mode ─────────────────────
  if (now - lastOutdoorCheck >= OUTDOOR_CHECK_MS) {
    if (outdoorLedMode == "auto") updateOutdoorLED();
    lastOutdoorCheck = now;
  }
  // ── PIN lockout expiry ────────────────────────────────────────────────────
  if (pinLocked && (now - pinLockoutStart >= PIN_LOCKOUT_MS)) {
    pinLocked = false; pinFailCount = 0;
    buzzerOff();
    Serial.println("[PIN] Lockout expired");
    StaticJsonDocument<32> doc;
    doc["result"] = "expired";
    char buf[32]; serializeJson(doc, buf);
    mqtt.publish(TOPIC_PIN_RESULT, buf);
  }
  // ── Auto-relock ───────────────────────────────────────────────────────────
  if (doorUnlocked && (now - unlockStartTime >= UNLOCK_DURATION_MS)) lockDoor();
  // ── PIR rearm ─────────────────────────────────────────────────────────────
  if (!pirEnabled && !pirManualDisabled &&
      (now - alertClearTime >= PIR_REARM_DELAY_MS)) {
    pirEnabled = true;
    Serial.println("[PIR] Re-enabled after alert");
  }
  // ── RFID lockout ──────────────────────────────────────────────────────────
  if (inLockout) {
    if (now - lockoutStartTime >= LOCKOUT_DURATION_MS) {
      inLockout = false; buzzerOff();
      Serial.println("[SECURITY] RFID Lockout expired");
      pendingSecPublish = true;
    } else {
      static unsigned long lastLP = 0;
      if (now - lastLP > 5000) {
        Serial.print("[SECURITY] RFID Locked — ");
        Serial.print((LOCKOUT_DURATION_MS - (now - lockoutStartTime)) / 1000);
        Serial.println("s remaining");
        lastLP = now;
      }
      mqtt.loop(); return;
    }
  }
  // ── PIR + intrusion ───────────────────────────────────────────────────────
  if (pirEnabled && !doorUnlocked) {
    bool motion = digitalRead(PIR_PIN);
    static unsigned long lastPIRPrint = 0;
    if (now - lastPIRPrint > 2000) {
      Serial.print("[PIR] "); Serial.println(motion ? "MOTION DETECTED" : "clear");
      lastPIRPrint = now;
    }
    if (motion && roomOccupied) lastMotionTime = now;
    if (motion && !roomOccupied && intrusionState == INTRUSION_NONE) {
      intrusionState  = INTRUSION_LEVEL1;
      level1StartTime = now;
      Serial.println("[INTRUSION] *** LEVEL 1 ***");
      buzzShort(2);
      pendingSecPublish = true;
    }
    if (intrusionState == INTRUSION_LEVEL1) {
      unsigned long elapsed = now - level1StartTime;
      static unsigned long lastCD = 0;
      if (now - lastCD > 2000) {
        if (elapsed < INTRUSION_GRACE_MS) {
          Serial.print("[INTRUSION] Card required — ");
          Serial.print((INTRUSION_GRACE_MS - elapsed) / 1000);
          Serial.println("s remaining");
        }
        lastCD = now;
      }
      if (elapsed >= INTRUSION_GRACE_MS) {
        intrusionState = INTRUSION_LEVEL2;
        buzzerOn();
        Serial.println("[INTRUSION] *** LEVEL 2 — continuous alarm ***");
        pendingSecPublish = true;
      }
    }
  }
  // ── Occupancy timeout ─────────────────────────────────────────────────────
  if (roomOccupied && (now - lastMotionTime >= OCCUPANCY_TIMEOUT_MS)) setEmpty();
  // ── Environment update every 3s ───────────────────────────────────────────
  if (now - lastEnvRead >= ENV_READ_INTERVAL_MS) {
    updateEnvironment();
    lastEnvRead = now;
  }
  // ── MQTT publish every 3s ─────────────────────────────────────────────────
  if (now - lastMqttPublish >= MQTT_PUBLISH_MS) {
    publishRoomStatus();
    lastMqttPublish = now;
  }
  // ── Card reading ──────────────────────────────────────────────────────────
  if (doorUnlocked) return;
  if (!rfid.PICC_IsNewCardPresent()) return;
  if (!rfid.PICC_ReadCardSerial())   return;
  lastUID = getUIDString();
  Serial.print("[SCAN] Card: "); Serial.println(lastUID);
  if (isAuthorized()) {
    failCount = 0;
    if (intrusionState != INTRUSION_NONE) {
      clearAlert();
      Serial.println("[INTRUSION] Cancelled by card");
    }
    setOccupied();
    unlockDoor();
    updateEnvironment();
    buzzShort(1);
  } else {
    handleFailedAttempt();
  }
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}