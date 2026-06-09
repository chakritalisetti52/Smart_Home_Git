// Board 2 — Final: Irrigation + Air Quality + MQTT
// Fan relay logic removed.
// Natural rise detector:
//   If moisture increases by 5% over about 4 minutes, skip watering.
// Air NORMAL  → green LED ON
// Air WARNING → yellow LED ON
// Air DANGER  → red LED blinking

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>

// ═══════════════════════════════════════════════════════════
// WiFi + MQTT
// ═══════════════════════════════════════════════════════════
const char* WIFI_SSID   = "CHAKRI";
const char* WIFI_PASS   = "Chakri@1436";
const char* MQTT_BROKER = "2969d736eeff49acab56cfd92850d501.s1.eu.hivemq.cloud";
const char* MQTT_USER   = "Chakri";
const char* MQTT_PASS   = "Kohli#18";
const int   MQTT_PORT   = 8883;
const char* CLIENT_ID   = "esp32-board2";

const char* TOPIC_IRR_STATUS  = "home/irrigation/status";
const char* TOPIC_AIR_STATUS  = "home/air/status";
const char* TOPIC_AIR_EVENT   = "home/air/event";
const char* TOPIC_IRR_CONTROL = "home/irrigation/control";
const char* TOPIC_AIR_CONTROL = "home/air/control";

// ═══════════════════════════════════════════════════════════
// IRRIGATION CONFIG
// ═══════════════════════════════════════════════════════════
#define SOIL_SENSOR_PIN    34
#define RELAY_PIN          23
#define FLOW_SENSOR_PIN    27

#define SENSOR_DRY_VALUE   2300
#define SENSOR_WET_VALUE   800

#define MOISTURE_VERY_DRY  20
#define MOISTURE_DRY       35
#define MOISTURE_SLIGHT    50

#define WATER_VERY_DRY     0.8
#define WATER_DRY          0.5
#define WATER_SLIGHT       0.3

#define POST_WATER_WAIT_MS 30000
#define IRRIGATION_MS      1000
#define MAX_PUMP_TIME_MS   60000
#define MQTT_PUBLISH_MS    3000

#define MOISTURE_HISTORY_SIZE   4
#define MOISTURE_RISE_THRESHOLD 5
#define MOISTURE_STORE_MS       60000

// ═══════════════════════════════════════════════════════════
// AIR QUALITY CONFIG
// ═══════════════════════════════════════════════════════════
#define MQ2_PIN        32
#define LED_GREEN      18
#define LED_YELLOW     19
#define LED_RED        21
#define BUZZER_PIN     25

#define RED_BLINK_MS   500

#define PPM_WARNING    500
#define PPM_DANGER     2000
#define RL_VALUE       10.0
#define BUFFER_SIZE    30
#define RATE_THRESHOLD 100.0
#define SUSTAINED_MS   120000
#define AIR_MS         2000

#define RO_UPDATE_MS   600000
#define MULTIPLIER_COOKING  1.5
#define MULTIPLIER_NIGHT    0.7
#define MULTIPLIER_NORMAL   1.0

#define STATE_NORMAL   0
#define STATE_WARNING  1
#define STATE_DANGER   2

// ═══════════════════════════════════════════════════════════
// IRRIGATION STATE
// ═══════════════════════════════════════════════════════════
volatile int  pulseCount        = 0;
float         totalLiters       = 0;
float         targetLiters      = 0;
bool          pumpState         = false;
unsigned long waitStartTime     = 0;
bool          waitingAfterWater = false;
unsigned long pumpStartTime     = 0;
unsigned long lastIrrigationMs  = 0;
bool          irrigationManual  = false;
int           lastMoisture      = 0;
float         lastFlowRate      = 0;

int           moistureHistory[MOISTURE_HISTORY_SIZE];
int           moistureHistIdx   = 0;
bool          moistureHistFull  = false;
unsigned long lastMoistureStore = 0;

// ═══════════════════════════════════════════════════════════
// AIR QUALITY STATE
// ═══════════════════════════════════════════════════════════
int           ppmBuffer[BUFFER_SIZE];
int           bufferIndex      = 0;
bool          bufferFull       = false;
int           currentState     = STATE_NORMAL;
float         Ro               = 9.83;
bool          calibrated       = false;
unsigned long sustainedStart   = 0;
bool          sustainedOn      = false;
unsigned long lastAirMs        = 0;
float         lastPPM          = 0;
int           lastADC          = 0;
unsigned long lastRoUpdate     = 0;
unsigned long lastRedBlinkMs   = 0;
bool          redBlinkState    = false;
bool          buzzerMuted      = false;
unsigned long buzzerSilenceUntil = 0;

// ── Irrigation prediction display state ──────────────────────────────────────
int           predictionOldest  = 0;
int           predictionCurrent = 0;
int           predictionRise    = 0;
bool          predictionReady   = false;
bool          predictionSkip    = false;
String        predictionStatus  = "collecting";
String        predictionReason  = "Collecting 4 minutes of moisture history";

// ═══════════════════════════════════════════════════════════
// MQTT + NETWORK
// ═══════════════════════════════════════════════════════════
WiFiClientSecure espClient;
PubSubClient     mqtt(espClient);
unsigned long    lastMqttPublish = 0;
bool             timeSynced = false;

// ═══════════════════════════════════════════════════════════
// NTP / TIME
// ═══════════════════════════════════════════════════════════
void syncNTP() {
  Serial.println("[NTP] Syncing time...");
  configTime(19800, 0, "time.google.com", "pool.ntp.org");
  struct tm t;
  int attempts = 0;
  while (!getLocalTime(&t) && attempts < 10) {
    delay(1000);
    Serial.print(".");
    attempts++;
  }
  if (getLocalTime(&t)) {
    timeSynced = true;
    Serial.println();
    Serial.printf("[NTP] Time synced: %02d:%02d:%02d\n", t.tm_hour, t.tm_min, t.tm_sec);
  } else {
    Serial.println("\n[NTP] Sync failed — using standard thresholds");
  }
}

int getCurrentHour() {
  if (!timeSynced) return -1;
  struct tm t;
  if (!getLocalTime(&t)) return -1;
  return t.tm_hour;
}

float getTimeMultiplier() {
  int hour = getCurrentHour();
  if (hour < 0) return MULTIPLIER_NORMAL;
  if (hour >= 18 && hour < 21) return MULTIPLIER_COOKING;
  if (hour >= 23 || hour < 6)  return MULTIPLIER_NIGHT;
  return MULTIPLIER_NORMAL;
}

String getTimePeriodName() {
  int hour = getCurrentHour();
  if (hour < 0) return "unknown";
  if (hour >= 18 && hour < 21) return "cooking";
  if (hour >= 23 || hour < 6)  return "night";
  return "normal";
}

// ═══════════════════════════════════════════════════════════
// FLOW SENSOR INTERRUPT
// ═══════════════════════════════════════════════════════════
void IRAM_ATTR pulseCounter() { pulseCount++; }

// ═══════════════════════════════════════════════════════════
// IRRIGATION FUNCTIONS
// ═══════════════════════════════════════════════════════════
void setPump(bool state) {
  if (state) {
    totalLiters = 0;
    digitalWrite(RELAY_PIN, HIGH);
    pumpState     = true;
    pumpStartTime = millis();
    Serial.println("[PUMP] >>> PUMP ON <<<");
  } else {
    digitalWrite(RELAY_PIN, LOW);
    pumpState = false;
    Serial.println("[PUMP] >>> PUMP OFF <<<");
  }
}

int readMoisture() {
  long sum = 0;
  for (int i = 0; i < 5; i++) { sum += analogRead(SOIL_SENSOR_PIN); delay(10); }
  int raw      = sum / 5;
  int moisture = map(raw, SENSOR_DRY_VALUE, SENSOR_WET_VALUE, 0, 100);
  return constrain(moisture, 0, 100);
}

void storeMoistureHistory(int moisture) {
  moistureHistory[moistureHistIdx] = moisture;
  moistureHistIdx = (moistureHistIdx + 1) % MOISTURE_HISTORY_SIZE;
  if (moistureHistIdx == 0) moistureHistFull = true;
}

bool isMoistureRisingNaturally(int currentMoisture) {
  int count = moistureHistFull ? MOISTURE_HISTORY_SIZE : moistureHistIdx;
  predictionCurrent = currentMoisture;
  predictionReady = (count >= 2);

  if (count < 2) {
    predictionOldest = currentMoisture;
    predictionRise = 0;
    predictionSkip = false;
    predictionStatus = "collecting";
    predictionReason = "Waiting for recent moisture history";
    return false;
  }

  int oldestIdx = moistureHistFull ? moistureHistIdx : 0;
  int oldestMoisture = moistureHistory[oldestIdx];
  int rise = currentMoisture - oldestMoisture;
  predictionOldest = oldestMoisture;
  predictionRise = rise;

  Serial.print("[PREDICT] Moisture history: oldest=");
  Serial.print(oldestMoisture);
  Serial.print("% current=");
  Serial.print(currentMoisture);
  Serial.print("% rise=");
  Serial.print(rise);
  Serial.println("%");

  if (rise >= MOISTURE_RISE_THRESHOLD) {
    predictionSkip = true;
    predictionStatus = "skip";
    predictionReason = "Natural moisture rise detected";
    Serial.println("[PREDICT] Natural rise detected — skipping watering");
    Serial.println("[PREDICT] Cause: recent rain or previous water still absorbing");
    return true;
  }

  predictionSkip = false;
  predictionStatus = "allowed";
  predictionReason = "No natural rise detected";
  return false;
}

float decideWaterVolume(int moisture) {
  if (moisture < MOISTURE_VERY_DRY) {
    Serial.print("[IRRIG] Very dry ("); Serial.print(moisture); Serial.println("%) → 0.8L");
    return WATER_VERY_DRY;
  } else if (moisture < MOISTURE_DRY) {
    Serial.print("[IRRIG] Dry ("); Serial.print(moisture); Serial.println("%) → 0.5L");
    return WATER_DRY;
  } else if (moisture < MOISTURE_SLIGHT) {
    Serial.print("[IRRIG] Slightly dry ("); Serial.print(moisture); Serial.println("%) → 0.3L");
    return WATER_SLIGHT;
  }
  return 0;
}

void handleIrrigation() {
  unsigned long now = millis();
  if (now - lastIrrigationMs < IRRIGATION_MS) return;
  lastIrrigationMs = now;

  noInterrupts();
  int count = pulseCount;
  pulseCount = 0;
  interrupts();

  lastFlowRate        = count / 7.5;
  float flowPerSecond = lastFlowRate / 60.0;
  if (pumpState) totalLiters += flowPerSecond;

  if (pumpState && (now - pumpStartTime > MAX_PUMP_TIME_MS)) {
    setPump(false);
    Serial.println("[PUMP] SAFETY cutoff");
    waitingAfterWater = true;
    waitStartTime     = now;
    return;
  }

  if (irrigationManual) return;

  if (!pumpState && (now - lastMoistureStore >= MOISTURE_STORE_MS)) {
    int m = readMoisture();
    storeMoistureHistory(m);
    lastMoistureStore = now;
    Serial.print("[PREDICT] Stored moisture: "); Serial.print(m); Serial.println("%");
  }

  if (waitingAfterWater) {
    if (now - waitStartTime < POST_WATER_WAIT_MS) {
      unsigned long rem = (POST_WATER_WAIT_MS - (now - waitStartTime)) / 1000;
      if ((now - waitStartTime) % 5000 < IRRIGATION_MS) {
        Serial.print("[PUMP] Settling — "); Serial.print(rem); Serial.println("s");
      }
      return;
    }
    waitingAfterWater = false;
    int m = readMoisture(); lastMoisture = m;
    Serial.print("[PUMP] Settle done. Moisture: "); Serial.print(m); Serial.println("%");
    bool naturalRise = isMoistureRisingNaturally(m);
    float vol = decideWaterVolume(m);
    if (vol > 0) {
      if (naturalRise) {
        Serial.println("[IRRIG] Skipping — moisture rising on its own");
      } else {
        targetLiters = vol; totalLiters = 0; setPump(true);
      }
    }
    return;
  }

  if (pumpState && totalLiters >= targetLiters) {
    setPump(false);
    Serial.print("[PUMP] Target: "); Serial.print(totalLiters, 2);
    Serial.print("L / "); Serial.println(targetLiters, 1);
    waitingAfterWater = true;
    waitStartTime     = now;
    return;
  }

  if (!pumpState) {
    int m = readMoisture(); lastMoisture = m;
    bool naturalRise = isMoistureRisingNaturally(m);
    float vol = decideWaterVolume(m);

    if (vol > 0) {
      if (naturalRise) {
        Serial.println("[IRRIG] Watering skipped — natural moisture rise detected");
        Serial.println("[IRRIG] Will recheck in next cycle");
      } else {
        targetLiters = vol; totalLiters = 0; setPump(true);
      }
    }

    Serial.print("[SOIL] Moisture:"); Serial.print(m);
    Serial.print("%  Flow:"); Serial.print(lastFlowRate, 1);
    Serial.print(" L/min  Pump:"); Serial.println(pumpState ? "ON" : "OFF");
  } else {
    Serial.print("[SOIL] Flow:"); Serial.print(lastFlowRate, 1);
    Serial.print(" L/min  Total:"); Serial.print(totalLiters, 2);
    Serial.print("L / "); Serial.println(targetLiters, 1);
  }
}

// ═══════════════════════════════════════════════════════════
// AIR QUALITY FUNCTIONS
// ═══════════════════════════════════════════════════════════
void buzzerOn()  { digitalWrite(BUZZER_PIN, HIGH); }
void buzzerOff() { digitalWrite(BUZZER_PIN, LOW);  }

void buzzShort(int n) {
  for (int i = 0; i < n; i++) {
    digitalWrite(BUZZER_PIN, HIGH); delay(300);
    digitalWrite(BUZZER_PIN, LOW);  delay(300);
  }
}

void setLEDs(int state) {
  digitalWrite(LED_GREEN,  state == STATE_NORMAL  ? HIGH : LOW);
  digitalWrite(LED_YELLOW, state == STATE_WARNING ? HIGH : LOW);

  if (state == STATE_DANGER) {
    redBlinkState  = true;
    lastRedBlinkMs = millis();
    digitalWrite(LED_RED, HIGH);
  } else {
    redBlinkState = false;
    digitalWrite(LED_RED, LOW);
  }
}

void handleDangerRedBlink() {
  if (currentState != STATE_DANGER) return;

  unsigned long now = millis();
  if (now - lastRedBlinkMs >= RED_BLINK_MS) {
    lastRedBlinkMs = now;
    redBlinkState = !redBlinkState;
    digitalWrite(LED_RED, redBlinkState ? HIGH : LOW);
  }
}

bool isBuzzerSilenced() {
  return millis() < buzzerSilenceUntil;
}

void applyAirBuzzer() {
  if (currentState == STATE_NORMAL) {
    buzzerOff();
    return;
  }

  if (buzzerMuted || isBuzzerSilenced()) {
    buzzerOff();
    return;
  }

  buzzerOn();
}

int readRawADC() {
  long sum = 0;
  for (int i = 0; i < 10; i++) { sum += analogRead(MQ2_PIN); delay(5); }
  return sum / 10;
}

float adcToPPM(int adc) {
  if (adc < 20) return 0;
  float vM = (adc / 4095.0) * 3.3;
  float vA = vM / 0.333;
  if (vA <= 0.1 || vA >= 4.9) return 0;
  float rs    = ((5.0 - vA) / vA) * RL_VALUE;
  float ratio = rs / Ro;
  if (ratio <= 0 || ratio > 20) return 0;
  return constrain(1000.0 * pow(ratio / 6.5, -2.3), 0, 10000);
}

float calibrateRo(int adc) {
  float vM = (adc / 4095.0) * 3.3;
  float vA = vM / 0.333;
  if (vA <= 0.1 || vA >= 4.9) return -1;
  return ((5.0 - vA) / vA) * RL_VALUE;
}

float getRateOfChange() {
  int count = bufferFull ? BUFFER_SIZE : bufferIndex;
  if (count < 6) return 0;
  int recent = 0, older = 0;
  for (int i = 0; i < 3; i++) {
    recent += ppmBuffer[(bufferIndex - 1 - i + BUFFER_SIZE) % BUFFER_SIZE];
    older  += ppmBuffer[(bufferIndex - 4 - i + BUFFER_SIZE) % BUFFER_SIZE];
  }
  return (float)(recent - older) / 6.0;
}

void updateAdaptiveBaseline(float ppm) {
  unsigned long now = millis();
  if (now - lastRoUpdate < RO_UPDATE_MS) return;
  lastRoUpdate = now;

  if (ppm > 100) return;

  int adc = readRawADC();
  float newRo = calibrateRo(adc);
  if (newRo > 2 && newRo < 30) {
    Ro = (Ro * 0.8) + (newRo * 0.2);
    Serial.print("[AIR] Adaptive Ro updated: ");
    Serial.print(Ro, 2);
    Serial.print(" kOhm  Period: ");
    Serial.println(getTimePeriodName());
  }
}

void publishAirEvent(const char* event, float ppm) {
  if (!mqtt.connected()) return;
  StaticJsonDocument<128> doc;
  doc["event"]  = event;
  doc["ppm"]    = (int)ppm;
  doc["period"] = getTimePeriodName();
  char buf[128]; serializeJson(doc, buf);
  mqtt.publish(TOPIC_AIR_EVENT, buf);
}

void handleAirQuality() {
  unsigned long now = millis();
  if (now - lastAirMs < AIR_MS) return;
  lastAirMs = now;

  lastADC = readRawADC();
  lastPPM = adcToPPM(lastADC);

  ppmBuffer[bufferIndex] = (int)lastPPM;
  bufferIndex = (bufferIndex + 1) % BUFFER_SIZE;
  if (bufferIndex == 0) bufferFull = true;

  float rate = getRateOfChange();
  updateAdaptiveBaseline(lastPPM);

  float mult         = getTimeMultiplier();
  float warnThresh   = PPM_WARNING * mult;
  float dangerThresh = PPM_DANGER * mult;

  static unsigned long lastPeriodLog = 0;
  if (now - lastPeriodLog > 60000) {
    Serial.print("[AIR] Period: "); Serial.print(getTimePeriodName());
    Serial.print("  Warning: "); Serial.print(warnThresh, 0);
    Serial.print(" ppm  Danger: "); Serial.print(dangerThresh, 0);
    Serial.print(" ppm  Ro: "); Serial.println(Ro, 2);
    lastPeriodLog = now;
  }

  int newState = STATE_NORMAL;
  if (lastPPM >= dangerThresh) {
    newState = STATE_DANGER; sustainedOn = false;
  } else if (lastPPM >= warnThresh) {
    newState = STATE_WARNING;
    if (!sustainedOn) { sustainedOn = true; sustainedStart = now; }
  } else {
    sustainedOn = false;
  }

  if (rate > RATE_THRESHOLD && newState == STATE_WARNING) {
    newState = STATE_DANGER;
    Serial.println("[AIR] *** RAPID ACCUMULATION ***");
  }
  if (sustainedOn && (now - sustainedStart > SUSTAINED_MS)) {
    newState = STATE_DANGER;
    Serial.println("[AIR] *** SUSTAINED ELEVATION ***");
  }

  if (newState != currentState) {
    currentState = newState;
    setLEDs(currentState);
    const char* stateStr = "NORMAL";

    if (currentState == STATE_NORMAL) {
      buzzerMuted = false;
      buzzerSilenceUntil = 0;
      buzzerOff();
      Serial.print("[AIR] → NORMAL  Period:");
      Serial.println(getTimePeriodName());
      stateStr = "NORMAL";
    } else if (currentState == STATE_WARNING) {
      if (!buzzerMuted && !isBuzzerSilenced()) buzzShort(2);
      Serial.print("[AIR] → WARNING  PPM:");
      Serial.print(lastPPM, 0);
      Serial.print("  Threshold:");
      Serial.println(warnThresh, 0);
      stateStr = "WARNING";
    } else {
      applyAirBuzzer();
      Serial.print("[AIR] → DANGER  PPM:");
      Serial.print(lastPPM, 0);
      Serial.print("  Threshold:");
      Serial.println(dangerThresh, 0);
      stateStr = "DANGER";
    }
    publishAirEvent(stateStr, lastPPM);
  }

  applyAirBuzzer();

  Serial.print("[MQ2] ADC:"); Serial.print(lastADC);
  Serial.print("  PPM:"); Serial.print(lastPPM, 0);
  Serial.print("  Thr:"); Serial.print(warnThresh, 0);
  Serial.print("/"); Serial.print(dangerThresh, 0);
  Serial.print("  Ro:"); Serial.print(Ro, 2);
  Serial.print("  → ");
  if (currentState == STATE_NORMAL)  Serial.println("NORMAL");
  if (currentState == STATE_WARNING) Serial.println("WARNING");
  if (currentState == STATE_DANGER)  Serial.println("DANGER");
}

// ═══════════════════════════════════════════════════════════
// MQTT PUBLISH
// ═══════════════════════════════════════════════════════════
void publishIrrigationStatus() {
  if (!mqtt.connected()) return;
  StaticJsonDocument<512> doc;
  doc["moisture"] = lastMoisture;
  doc["pump"]     = pumpState ? "on" : "off";
  doc["flow"]     = lastFlowRate;
  doc["total"]    = totalLiters;
  doc["target"]   = targetLiters;
  doc["mode"]     = irrigationManual ? "manual" : "auto";
  doc["settling"] = waitingAfterWater;
  doc["predictionStatus"]  = predictionStatus;
  doc["predictionReason"]  = predictionReason;
  doc["predictionReady"]   = predictionReady;
  doc["predictionSkip"]    = predictionSkip;
  doc["predictionOldest"]  = predictionOldest;
  doc["predictionCurrent"] = predictionCurrent;
  doc["predictionRise"]    = predictionRise;
  doc["predictionWindow"]  = MOISTURE_HISTORY_SIZE;
  doc["predictionThreshold"] = MOISTURE_RISE_THRESHOLD;
  char buf[512]; serializeJson(doc, buf);
  mqtt.publish(TOPIC_IRR_STATUS, buf);
}

void publishAirStatus() {
  if (!mqtt.connected()) return;
  StaticJsonDocument<224> doc;
  doc["ppm"]        = (int)lastPPM;
  doc["adc"]        = lastADC;
  doc["calibrated"] = calibrated;
  doc["ro"]         = Ro;
  doc["period"]     = getTimePeriodName();
  doc["multiplier"] = getTimeMultiplier();
  doc["buzzerMuted"] = buzzerMuted;
  doc["buzzerSilenced"] = isBuzzerSilenced();
  const char* s = "NORMAL";
  if (currentState == STATE_WARNING) s = "WARNING";
  if (currentState == STATE_DANGER)  s = "DANGER";
  doc["state"] = s;
  char buf[224]; serializeJson(doc, buf);
  mqtt.publish(TOPIC_AIR_STATUS, buf);
}

// ═══════════════════════════════════════════════════════════
// MQTT CALLBACK
// ═══════════════════════════════════════════════════════════
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  Serial.print("[MQTT] Received: "); Serial.print(topic);
  Serial.print(" → "); Serial.println(msg);

  StaticJsonDocument<128> doc;
  if (deserializeJson(doc, msg) != DeserializationError::Ok) return;

  String t = String(topic);

  if (t == TOPIC_IRR_CONTROL) {
    if (doc.containsKey("mode")) {
      String mode = doc["mode"].as<String>();
      irrigationManual = (mode == "manual");
      Serial.print("[CTRL] Irrigation: "); Serial.println(mode);
    }
    if (doc.containsKey("pump")) {
      String cmd = doc["pump"].as<String>();
      if (cmd == "on") {
        irrigationManual = true;
        targetLiters = 999;
        totalLiters  = 0;
        setPump(true);
      } else if (cmd == "off") {
        setPump(false);
        waitingAfterWater = false;
      }
    }
  }

  if (t == TOPIC_AIR_CONTROL) {
    if (doc["resetAlert"] == true) {
      buzzerSilenceUntil = millis() + 10000;
      buzzerOff();
      Serial.println("[CTRL] Air alert reset — buzzer silenced for 10s");
      publishAirEvent("RESET_10S", lastPPM);
    }

    if (doc["muteBuzzer"] == true) {
      buzzerMuted = true;
      buzzerSilenceUntil = 0;
      buzzerOff();
      Serial.println("[CTRL] Air buzzer muted until air returns normal");
      publishAirEvent("BUZZER_MUTED", lastPPM);
    }

    if (doc["muteBuzzer"] == false) {
      buzzerMuted = false;
      Serial.println("[CTRL] Air buzzer unmuted");
      publishAirEvent("BUZZER_UNMUTED", lastPPM);
      applyAirBuzzer();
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
  Serial.print("[WiFi] Connected — IP: "); Serial.println(WiFi.localIP());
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
      mqtt.subscribe(TOPIC_IRR_CONTROL);
      mqtt.subscribe(TOPIC_AIR_CONTROL);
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

  pinMode(RELAY_PIN,       OUTPUT);
  pinMode(FLOW_SENSOR_PIN, INPUT);
  digitalWrite(RELAY_PIN, LOW);
  attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_PIN), pulseCounter, RISING);

  pinMode(LED_GREEN,  OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  pinMode(LED_RED,    OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  digitalWrite(BUZZER_PIN, LOW);
  setLEDs(STATE_NORMAL);

  for (int i = 0; i < MOISTURE_HISTORY_SIZE; i++) moistureHistory[i] = 0;

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  connectWiFi();
  syncNTP();
  connectMQTT();

  Serial.println("============================================");
  Serial.println("  Board 2 — Irrigation + Air Quality Final");
  Serial.println("============================================");
  Serial.println("IRRIGATION — variable volume + prediction:");
  Serial.println("  < 20% → 0.8L  20-35% → 0.5L  35-50% → 0.3L");
  Serial.println("  Natural rise 5%+ in 4min → skip watering");
  Serial.println("AIR QUALITY outputs:");
  Serial.println("  NORMAL  : Green ON");
  Serial.println("  WARNING : Yellow ON");
  Serial.println("  DANGER  : Red blinking");
  Serial.println("AIR QUALITY — adaptive time-of-day baseline:");
  Serial.println("  Cooking 6PM-9PM  : thresholds x1.5 (lenient)");
  Serial.println("  Night  11PM-6AM  : thresholds x0.7 (sensitive)");
  Serial.println("  Normal other hrs : standard thresholds");
  Serial.println("--------------------------------------------");

  Serial.println("Waiting for MQ-2 warmup (ADC > 200)...");
  int warmADC = 0; int att = 0;
  while (warmADC < 200 && att < 36) {
    warmADC = readRawADC();
    Serial.print("MQ-2 ADC: "); Serial.println(warmADC);
    if (warmADC < 200) delay(5000);
    att++;
  }

  if (warmADC >= 200) {
    Serial.println("MQ-2 warm. Calibrating Ro...");
    float rsSum = 0; int valid = 0;
    for (int i = 0; i < 10; i++) {
      int adc = readRawADC();
      float rs = calibrateRo(adc);
      if (rs > 2 && rs < 30) { rsSum += rs; valid++; }
      Serial.print("."); delay(1000);
    }
    Serial.println();
    if (valid >= 5) {
      Ro = rsSum / valid; calibrated = true;
      Serial.print("Ro = "); Serial.print(Ro, 2); Serial.println(" kOhm");
    } else {
      Serial.println("Using default Ro=9.83");
    }
  } else {
    Serial.println("MQ-2 cold — using default Ro=9.83");
  }

  lastRoUpdate = millis();
  Serial.println("--------------------------------------------");
  Serial.println("Both systems running.");
  Serial.println("============================================");
}

// ═══════════════════════════════════════════════════════════
// MAIN LOOP
// ═══════════════════════════════════════════════════════════
void loop() {
  if (WiFi.status() != WL_CONNECTED) { connectWiFi(); syncNTP(); return; }
  if (!mqtt.connected())              { connectMQTT(); return; }
  mqtt.loop();

  handleIrrigation();
  handleAirQuality();
  handleDangerRedBlink();
  applyAirBuzzer();

  unsigned long now = millis();
  if (now - lastMqttPublish >= MQTT_PUBLISH_MS) {
    publishIrrigationStatus();
    publishAirStatus();
    lastMqttPublish = now;
  }
}
