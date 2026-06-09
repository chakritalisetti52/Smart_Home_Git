# IoT-Based Smart Home using ESP32 and MQTT

<p align="center">
  <img src="https://img.shields.io/badge/Platform-ESP32-blue?style=for-the-badge&logo=espressif" />
  <img src="https://img.shields.io/badge/Protocol-MQTT-green?style=for-the-badge" />
  <img src="https://img.shields.io/badge/Broker-HiveMQ%20Cloud-orange?style=for-the-badge" />
  <img src="https://img.shields.io/badge/Dashboard-HTML%20%2B%20JS-yellow?style=for-the-badge" />
  <img src="https://img.shields.io/badge/Status-Complete-brightgreen?style=for-the-badge" />
</p>

> **College Evaluation Project — Amrita School of Engineering, Bengaluru**
> A fully functional IoT-based smart home system built on two ESP32 microcontrollers communicating over MQTT, featuring real-time security monitoring, intelligent environment control, smart irrigation with prediction, air quality detection, and a live web dashboard.

---

## Table of Contents

- [Project Overview](#project-overview)
- [Key Features](#key-features)
- [System Architecture](#system-architecture)
- [Hardware Requirements](#hardware-requirements)
- [Circuit Connections](#circuit-connections)
- [Software Requirements](#software-requirements)
- [Repository Structure](#repository-structure)
- [Configuration](#configuration)
- [Installation and Flashing](#installation-and-flashing)
- [Web Dashboard Setup](#web-dashboard-setup)
- [MQTT Topic Reference](#mqtt-topic-reference)
- [Feature Details](#feature-details)
- [Project Report Highlights](#project-report-highlights)
- [Known Limitations](#known-limitations)
- [License](#license)

---

## Project Overview

This project implements a complete smart home automation system using two ESP32 development boards, a cloud-based MQTT broker (HiveMQ), and a single-file HTML web dashboard. The system covers four real-world automation domains:

| Domain | Board | Sensors | Actuators |
|---|---|---|---|
| Security + Access Control | Board 1 | RC522 RFID, HC-SR501 PIR | SG90 Servo, Active Buzzer |
| Environment Control | Board 1 | DHT22, LDR | 12V Fan (PWM), Room LED (PWM) |
| Outdoor Lighting | Board 1 | RTC (NTP via WiFi) | 12V Outdoor LED via MOSFET |
| Smart Irrigation | Board 2 | Capacitive Soil Sensor, YF-S201 Flow | 12V Pump via Relay |
| Air Quality Monitoring | Board 2 | MQ-2 Gas Sensor | Status LEDs, Active Buzzer |

All system state is published to HiveMQ Cloud over TLS-encrypted MQTT. The web dashboard subscribes via WebSocket and provides live readings, historical trend charts, and full remote control — with no backend server required.

---

## Key Features

### Security and Access Control
- **Dual-method door unlock** — RFID card tap or 4-digit PIN from the web dashboard
- **Two-level intrusion detection** — Level 1 gives a 10-second grace period for card/PIN entry; Level 2 activates continuous alarm
- **RFID lockout** — 3 failed card scans trigger a 30-second buzzer lockout
- **PIN lockout** — 3 wrong PIN attempts trigger a 30-second lockout, independently from RFID
- **Auto-relock** — servo returns to locked position after 5 seconds automatically
- **Remote unlock** — single-tap unlock from the web dashboard

### Environment Control
- **Heat Index fan control** — fan speed is driven by the Steadman-Rothfusz heat index (perceived temperature combining temperature and humidity), not raw temperature. Same 31°C reads differently at 40% vs 80% humidity
- **Ambient light LED control** — room LED brightness automatically adjusts based on LDR reading in auto mode
- **Occupancy-based shutoff** — PIR sensor tracks room presence; fan and LED turn off automatically after 30 seconds of no motion
- **Manual override** — web dashboard allows Force ON, Force OFF, or custom speed/brightness via slider

### Outdoor LED (12V)
- **Automatic night mode** — LED turns ON at 6:00 PM and OFF at 6:00 AM using NTP-synced real time (IST)
- **Manual override** — web dashboard provides Force ON, Force OFF, and Auto modes

### Smart Irrigation
- **Variable volume dispensing** — delivers 0.8L (very dry), 0.5L (dry), or 0.3L (slightly dry) based on soil moisture reading
- **Natural rise prediction** — stores moisture readings every 60 seconds in a 10-slot circular buffer. If moisture rose ≥5% in the last 10 minutes without the pump running, the system skips watering (rain or previous water still absorbing)
- **Safety cutoff** — if the flow sensor detects no flow for 60 seconds while pump is running, the pump shuts off automatically
- **Post-watering settle** — 30-second cooldown after each watering cycle before re-evaluation

### Air Quality Monitoring
- **Time-of-day adaptive thresholds** — the same gas reading is evaluated differently based on time. Cooking hours (6–9 PM) use 1.5× multiplier (more lenient); night hours (11 PM–6 AM) use 0.7× (more sensitive); normal hours use standard thresholds
- **Adaptive Ro baseline** — MQ-2 sensor baseline resistance (Ro) self-updates every 10 minutes during clean-air periods using a weighted average (80% old, 20% new), compensating for sensor drift
- **Rate-of-rise detection** — rapid PPM accumulation escalates state to DANGER even if absolute threshold hasn't been crossed
- **Sustained elevation escalation** — WARNING state sustained for 2 minutes automatically escalates to DANGER

### Web Dashboard
- **Single HTML file** — no server, no install; open in any browser
- **MQTT over WebSocket** — connects directly to HiveMQ Cloud
- **Login screen** — password protection with 3-attempt lockout
- **5 panels** — Security, Environment, Irrigation, Air Quality, System Overview
- **Live trend charts** — temperature, humidity, heat index, fan speed, soil moisture, and PPM over time (Chart.js)
- **PIN pad** — ATM-style 4-digit keypad on dashboard sends encrypted pin to Board 1
- **Real-time heartbeat** — dashboard shows each board online/offline status within 10 seconds of disconnect

---

## System Architecture

```
┌─────────────────────────────────────────────────────────┐
│                    User Interface                        │
│              Web Dashboard (HTML + JS)                   │
│         MQTT over WebSocket — Port 8884/TLS              │
└──────────────────────┬──────────────────────────────────┘
                       │
                       ▼
┌─────────────────────────────────────────────────────────┐
│              HiveMQ Cloud MQTT Broker                    │
│          TLS Port 8883 (ESP32) / WSS Port 8884 (Web)     │
│                                                         │
│   Topics:  home/room/status    home/room/control        │
│            home/security/status home/security/pin       │
│            home/security/pinResult                      │
│            home/irrigation/status home/irrigation/control│
│            home/air/status     home/air/event           │
│            home/air/control                             │
└──────────┬─────────────────────────┬────────────────────┘
           │ WiFi TLS MQTT           │ WiFi TLS MQTT
           ▼                         ▼
┌──────────────────┐       ┌──────────────────────────────┐
│  ESP32 Board 1   │       │       ESP32 Board 2           │
│  Security +      │       │  Irrigation + Air Quality     │
│  Environment     │       │                              │
│                  │       │                              │
│  RFID RC522      │       │  Soil Moisture Sensor        │
│  HC-SR501 PIR    │       │  YF-S201 Flow Sensor         │
│  DHT22           │       │  MQ-2 Gas Sensor             │
│  LDR             │       │  5V Relay + 12V Pump         │
│  SG90 Servo      │       │  3× Status LEDs              │
│  Active Buzzer   │       │  Active Buzzer               │
│  12V Fan (MOSFET)│       └──────────────────────────────┘
│  Room LED (MOSFET│
│  Outdoor LED MOSFET)
└──────────────────┘
         ↑
   Note: The two boards never communicate directly.
   All data routes through HiveMQ Cloud.
```

---

## Hardware Requirements

### Common to Both Boards
| Component | Quantity | Purpose |
|---|---|---|
| ESP32 DevKit V1 (38-pin) | 2 | Microcontrollers |
| 12V 2A SMPS power adapter | 1–2 | Main power supply |
| LM2596 DC-DC Buck Converter | 1–2 | 12V → 5V for ESP32 and servos |
| Breadboard (830-point) | 2 | Prototyping |
| Jumper wires (M-M, M-F) | assorted | Connections |

### Board 1 — Security + Environment
| Component | Quantity | Notes |
|---|---|---|
| RC522 RFID Reader Module | 1 | 3.3V SPI — never connect to 5V |
| RFID Cards/Key Fobs | 2+ | 13.56 MHz Mifare cards |
| HC-SR501 PIR Motion Sensor | 1 | Adjust sensitivity and time-delay pots |
| DHT22 Temperature/Humidity Sensor | 1 | With or without breakout module |
| LDR (Light Dependent Resistor) | 1 | 5mm GL5528 or similar |
| SG90 Micro Servo Motor | 1 | For door lock simulation |
| Active Buzzer 5V | 1 | Active type (not passive) |
| 12V DC Fan | 1 | 3-wire with PWM control |
| 12V LED Strip or Module (Room) | 1 | Indoor lighting |
| 12V LED Module (Outdoor) | 1 | Outdoor area light |
| IRLZ44N N-Channel MOSFET | 3 | Fan, room LED, outdoor LED drivers |
| 1N4007 Rectifier Diode | 3 | Flyback protection for inductive loads |
| 10kΩ Resistor | 5 | LDR divider, MOSFET gate pull-downs, DHT22 pull-up |
| 220Ω Resistor | 3 | MOSFET gate series resistors |
| 100µF Electrolytic Capacitor | 1 | Decoupling near servo (optional) |

### Board 2 — Irrigation + Air Quality
| Component | Quantity | Notes |
|---|---|---|
| Capacitive Soil Moisture Sensor | 1 | 3.3V — use capacitive not resistive |
| YF-S201 Hall-Effect Flow Sensor | 1 | 5V, pulse output |
| MQ-2 Gas/Smoke Sensor | 1 | **Requires 5V heater power** |
| 5V Single-Channel Relay Module | 1 | Normally-Closed for fail-safe |
| 12V Submersible Water Pump | 1 | Under 1A rated current |
| 5mm LED — Green | 1 | Normal air quality |
| 5mm LED — Yellow | 1 | Warning |
| 5mm LED — Red | 1 | Danger |
| Active Buzzer 5V | 1 | Air quality alarm |
| 10kΩ Resistor | 2 | MQ-2 AO voltage divider (mandatory) |
| 220Ω Resistor | 3 | LED current limiters |

---

## Circuit Connections

### Board 1 — Complete Pin Map

| GPIO | Function | Component | Notes |
|---|---|---|---|
| GPIO 5 | DHT22 DATA | DHT22 Pin 2 | 10kΩ pull-up between VCC and DATA |
| GPIO 13 | Servo PWM | SG90 signal (orange) | Signal wire |
| GPIO 14 | PIR output | HC-SR501 OUT | Digital input |
| GPIO 16 | Outdoor LED gate | MOSFET Gate | 220Ω series + 10kΩ pull-down |
| GPIO 17 | Buzzer | Buzzer (+) | Active HIGH |
| GPIO 18 | Fan PWM | MOSFET Gate | 220Ω series + 10kΩ pull-down |
| GPIO 19 | Room LED PWM | MOSFET Gate | 220Ω series + 10kΩ pull-down |
| GPIO 21 | RFID SDA (SS) | RC522 SDA | SPI Chip Select |
| GPIO 25 | RFID SCK | RC522 SCK | SPI Clock |
| GPIO 26 | RFID MOSI | RC522 MOSI | SPI Data out |
| GPIO 32 | RFID MISO | RC522 MISO | SPI Data in |
| GPIO 33 | RFID RST | RC522 RST | Reset |
| GPIO 35 | LDR Analog | LDR junction | Input-only ADC pin |
| 3V3 | Power | RC522 VCC, LDR top, DHT22 VCC | 3.3V sensors only |
| VIN | Power in | 5V rail (LM2596 out) | Never via USB simultaneously |
| GND | Common GND | All components | Must be common across entire system |

**MOSFET circuit (same for Fan GPIO 18, Room LED GPIO 19, Outdoor LED GPIO 16):**
```
ESP32 GPIO ── 220Ω ── Gate (IRLZ44N)
                         │
                     10kΩ (Gate to Source pull-down)
                         │
                       Source ── GND rail
                         │
                       Drain ── Load (−) wire
                         │
                   Load (+) wire ── 12V rail

1N4007 diode: Cathode (band) → 12V/Load(+) side
              Anode           → Drain/Load(−) side
```

### Board 2 — Complete Pin Map

| GPIO | Function | Component | Notes |
|---|---|---|---|
| GPIO 23 | Pump relay trigger | Relay IN | Active HIGH |
| GPIO 18 | Green LED | LED + 220Ω | Normal state |
| GPIO 19 | Yellow LED | LED + 220Ω | Warning state |
| GPIO 21 | Red LED | LED + 220Ω | Danger state |
| GPIO 25 | Buzzer | Buzzer (+) | Active HIGH |
| GPIO 27 | Flow sensor pulse | YF-S201 signal | Interrupt-driven |
| GPIO 32 | MQ-2 analog | Voltage divider junction | See note below |
| GPIO 34 | Soil sensor analog | Sensor AO | Input-only ADC pin |
| 5V rail | Power | MQ-2 VCC, Flow sensor VCC, Relay VCC | 5V loads |
| 3V3 | Power | Soil sensor VCC | 3.3V sensor only |
| GND | Common GND | All components | |

**MQ-2 voltage divider (mandatory — do not skip):**
```
MQ-2 AO output ── R1 (10kΩ) ── junction ── R2 (10kΩ) ── GND
                                    │
                                GPIO 32

MQ-2 AO can reach 5V. ESP32 ADC maximum is 3.3V.
The divider halves the voltage to a safe ~2.5V maximum.
```

---

## Software Requirements

### Arduino IDE Setup
- Arduino IDE 2.x or later
- ESP32 board package: `esp32 by Espressif Systems` v3.x
  - Boards Manager URL: `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`

### Required Libraries

| Library | Version | Install via |
|---|---|---|
| MFRC522 | 1.4.12 | Library Manager |
| ESP32Servo | 3.2.0 | Library Manager |
| DHT sensor library (Adafruit) | 1.4.7 | Library Manager |
| Adafruit Unified Sensor | 1.1.15 | Library Manager (dependency) |
| PubSubClient | 2.8 | Library Manager |
| ArduinoJson | 7.x | Library Manager |

All other includes (`WiFi.h`, `WiFiClientSecure.h`, `SPI.h`, `time.h`) are part of the ESP32 core — no separate install needed.

### Web Dashboard
- Any modern browser (Chrome, Firefox, Edge)
- No server, no Node.js, no npm
- Internet connection for CDN libraries (mqtt.js, Chart.js) and HiveMQ broker

---

## Repository Structure

```
IoT-Smart-Home-ESP32-MQTT/
│
├── firmware/
│   ├── board1_final_v2/
│   │   └── board1_final_v2.ino          # Board 1 complete firmware
│   └── board2_final/
│       └── board2_final.ino             # Board 2 complete firmware
│
├── dashboard/
│   └── smart_home_dashboard.html        # Complete web dashboard (single file)
│
├── diagrams/
│   ├── system_block_diagram.svg         # System architecture overview
│   ├── board1_circuit.svg               # Board 1 hardware wiring
│   └── board2_circuit.svg               # Board 2 hardware wiring
│
├── docs/
│   └── pin_reference.md                 # Quick pin-to-pin reference
│
└── README.md
```

---

## Configuration

Before flashing, open each `.ino` file and update the configuration section at the top.

### Board 1 and Board 2 — WiFi + MQTT credentials

```cpp
// WiFi
const char* WIFI_SSID   = "YOUR_WIFI_SSID";
const char* WIFI_PASS   = "YOUR_WIFI_PASSWORD";

// HiveMQ Cloud
const char* MQTT_BROKER = "YOUR_CLUSTER_ID.s1.eu.hivemq.cloud";
const char* MQTT_USER   = "YOUR_HIVEMQ_USERNAME";
const char* MQTT_PASS   = "YOUR_HIVEMQ_PASSWORD";
const int   MQTT_PORT   = 8883;
```

### Board 1 — Door PIN

```cpp
const char* DOOR_PIN = "1234";   // Change to your preferred 4-digit PIN
```

### Web Dashboard — credentials

Open `smart_home_dashboard.html` and edit the config block near the top of the `<script>` section:

```javascript
const SITE_PASSWORD = 'smarthome2025';   // Change to your preferred login password
const MQTT_BROKER   = 'wss://YOUR_CLUSTER_ID.s1.eu.hivemq.cloud:8884/mqtt';
const MQTT_USER     = 'YOUR_HIVEMQ_USERNAME';
const MQTT_PASS     = 'YOUR_HIVEMQ_PASSWORD';
```

### HiveMQ Cloud Setup

1. Create a free account at [hivemq.com/mqtt-cloud-broker](https://www.hivemq.com/mqtt-cloud-broker/)
2. Create a new cluster (free tier is sufficient)
3. Under **Access Management**, create a credential with publish/subscribe permissions
4. Note your cluster URL, username, and password
5. The free tier supports up to 100 concurrent connections — more than enough for this project

---

## Installation and Flashing

### Step 1 — Clone the repository

```bash
git clone https://github.com/YOUR_USERNAME/IoT-Smart-Home-ESP32-MQTT.git
cd IoT-Smart-Home-ESP32-MQTT
```

### Step 2 — Install Arduino IDE dependencies

1. Open Arduino IDE
2. Go to **File → Preferences** and add the ESP32 board manager URL
3. Go to **Tools → Board → Boards Manager**, search `esp32`, install the Espressif package
4. Go to **Tools → Manage Libraries** and install each library listed in the [Software Requirements](#software-requirements) section

### Step 3 — Flash Board 1

1. Open `firmware/board1_final_v2/board1_final_v2.ino`
2. Update WiFi, MQTT, and PIN credentials
3. Select board: **Tools → Board → ESP32 Dev Module**
4. Set upload speed: **921600**
5. Select the correct COM port
6. Click **Upload**
7. Open Serial Monitor at **115200 baud** — verify output:
   ```
   [WiFi] Connected — IP: 192.168.x.x
   [NTP] Synced: HH:MM:SS IST
   [MQTT] Connecting... connected
   Board 1 — Final v2
   ```

### Step 4 — Flash Board 2

1. Open `firmware/board2_final/board2_final.ino`
2. Update WiFi and MQTT credentials
3. Repeat the same flash process as Board 1
4. Serial Monitor should show:
   ```
   [WiFi] Connected
   [NTP] Synced
   [MQTT] Connecting... connected
   Waiting for MQ-2 warmup...
   ```
   > **Note:** MQ-2 warmup takes 2–5 minutes on first power-up. The system waits for ADC > 200 before calibrating Ro. For first-time use, a 24–48 hour burn-in of the MQ-2 sensor produces more stable baseline readings.

### Step 5 — Verify with MQTT Explorer

1. Download [MQTT Explorer](http://mqtt-explorer.com/)
2. Connect to your HiveMQ cluster using your credentials
3. You should see `home/room/status` and `home/air/status` publishing every 3 seconds

---

## Web Dashboard Setup

1. Open `dashboard/smart_home_dashboard.html` in any browser
2. Enter the dashboard password (default: `smarthome2025`)
3. The dashboard connects to HiveMQ via WebSocket automatically
4. Both board status dots in the header turn green within 10 seconds if boards are online

The dashboard requires an internet connection to load CDN resources (mqtt.js and Chart.js). If deploying on a local network without internet, download those libraries locally and update the `<script>` src tags.

**Dashboard panels:**

| Panel | Description |
|---|---|
| 🔐 Security | Door lock, intrusion state, PIN pad, RFID log, outdoor LED control |
| 🌡 Environment | Temp, humidity, heat index, fan and LED auto/manual control |
| 💧 Irrigation | Soil moisture, pump control, flow rate, prediction status |
| 💨 Air Quality | PPM state indicator, time-of-day thresholds, Ro, event log |
| 📊 Overview | Both boards summary, combined event timeline, system health |

---

## MQTT Topic Reference

### Board 1 — Publishes

| Topic | Description | Key Fields |
|---|---|---|
| `home/room/status` | All sensor readings and states | `temp`, `hum`, `heatIndex`, `fan`, `led`, `ldr`, `occupied`, `door`, `intrusion`, `fanMode`, `ledMode`, `outdoorLed`, `outdoorLedMode`, `pirEnabled`, `pinLocked`, `hour` |
| `home/security/status` | Security-specific events | `door`, `intrusion`, `lockout`, `lastUID`, `pinLocked` |
| `home/security/pinResult` | PIN attempt result | `result` (granted/denied/lockout/locked/expired), `remaining` |

### Board 1 — Subscribes

| Topic | Command Payload Example | Effect |
|---|---|---|
| `home/room/control` | `{"fanMode":"auto"}` | Fan returns to heat-index-based auto control |
| `home/room/control` | `{"fanMode":"manual","fanSpeed":70}` | Fan set to 70% speed |
| `home/room/control` | `{"ledMode":"auto"}` | LED returns to LDR-based auto control |
| `home/room/control` | `{"ledMode":"manual","ledBrightness":50}` | LED set to 50% brightness |
| `home/room/control` | `{"unlock":true}` | Unlocks door for 5 seconds |
| `home/room/control` | `{"resetAlert":true}` | Clears intrusion alert and stops buzzer |
| `home/room/control` | `{"pirEnable":false}` | Disables PIR motion detection |
| `home/room/control` | `{"outdoorLed":"auto"}` | Outdoor LED follows 6PM–6AM schedule |
| `home/room/control` | `{"outdoorLed":"on"}` | Outdoor LED forced ON |
| `home/room/control` | `{"outdoorLed":"off"}` | Outdoor LED forced OFF |
| `home/security/pin` | `{"pin":"1234"}` | Sends PIN attempt to Board 1 |

### Board 2 — Publishes

| Topic | Description | Key Fields |
|---|---|---|
| `home/irrigation/status` | Soil, pump, flow, prediction data | `moisture`, `pump`, `flow`, `total`, `target`, `mode`, `settling`, `predictionReady`, `predictionOldest`, `predictionCurrent`, `predictionRise`, `predictionSkip`, `predictionStatus` |
| `home/air/status` | Air quality readings and thresholds | `ppm`, `adc`, `ro`, `calibrated`, `state`, `period`, `multiplier` |
| `home/air/event` | State change events | `event` (NORMAL/WARNING/DANGER/RESET), `ppm`, `period` |

### Board 2 — Subscribes

| Topic | Command Payload Example | Effect |
|---|---|---|
| `home/irrigation/control` | `{"pump":"on"}` | Forces pump ON (manual mode) |
| `home/irrigation/control` | `{"pump":"off"}` | Stops pump immediately |
| `home/irrigation/control` | `{"mode":"auto"}` | Returns to automatic moisture-based control |
| `home/air/control` | `{"resetAlert":true}` | Resets air quality state to NORMAL |
| `home/air/control` | `{"muteBuzzer":true}` | Silences buzzer without resetting state |

---

## Feature Details

### Heat Index Calculation

Fan speed is determined by the **Steadman-Rothfusz heat index** — a measure of perceived temperature combining actual temperature and relative humidity. This is the same formula used by NOAA (National Oceanic and Atmospheric Administration).

```
HI = −8.78 + 1.61T + 2.34RH − 0.14T·RH − 0.012T² − 0.016RH²
     + 0.002T²·RH + 0.0007T·RH² − 0.000003T²·RH²

T  = Temperature in °C
RH = Relative Humidity in %
Valid for T > 26°C and RH > 40%
```

**Fan speed thresholds based on heat index:**

| Heat Index | Fan PWM | Approx Speed |
|---|---|---|
| Below 27°C | 0 (off) | 0% |
| 27°C – 32°C | 130/255 | ~51% |
| 32°C – 38°C | 178/255 | ~70% |
| 38°C – 41°C | 204/255 | ~80% |
| Above 41°C | 255/255 | 100% |

### Irrigation Prediction Algorithm

Before every watering cycle, the system evaluates whether watering is actually needed:

1. Stores a soil moisture reading every 60 seconds when the pump is off
2. Maintains a circular buffer of 10 readings (10-minute history)
3. Compares the current reading against the oldest reading in the buffer
4. If `(current − oldest) ≥ 5%` — moisture is rising naturally — **skip watering**
5. Reason logged: "Natural moisture rise detected — rain or previous water still absorbing"

This prevents overwatering when it has recently rained or when the last irrigation cycle is still being absorbed by the soil.

### MQ-2 Time-of-Day Adaptive Thresholds

| Period | Hours | Threshold Multiplier | Warning PPM | Danger PPM |
|---|---|---|---|---|
| Normal | 6AM – 6PM, 9PM – 11PM | 1.0× | 500 | 2000 |
| Cooking | 6PM – 9PM | 1.5× | 750 | 3000 |
| Night | 11PM – 6AM | 0.7× | 350 | 1400 |

The adaptive Ro baseline is updated every 10 minutes during clean-air periods using a weighted average: `Ro_new = 0.8 × Ro_old + 0.2 × Ro_measured`. This compensates for long-term sensor drift without restarting calibration.

---

## Project Report Highlights

This project was built and evaluated as part of the IoT Systems course at Amrita School of Engineering, Bengaluru. The following design decisions are worth noting for academic context:

**Intelligence over simple threshold triggering:**
The system incorporates three layers of intelligent behaviour beyond basic sensor-actuator coupling: heat index fan control (physics-based), irrigation natural rise prediction (time-series analysis), and adaptive MQ-2 thresholds (context-aware classification). Each of these was deliberately designed to be explainable and demonstrable during evaluation.

**Decoupled architecture:**
The two ESP32 boards communicate exclusively through the MQTT broker — they have no direct wired or wireless link. This makes the system extensible: a third board could be added to the same topic namespace without modifying existing firmware.

**Fail-safe defaults:**
The relay uses the Normally-Closed (NC) contact: if the microcontroller resets or loses power, the relay de-energizes and the pump stops. MOSFET gate pull-down resistors ensure fans and LEDs are off during ESP32 boot before GPIO pins are initialized.

**Deferred action pattern:**
MQTT callback functions in PubSubClient must not call `client.publish()` directly (nested publish inside callback causes stack issues on ESP32). All side-effects are deferred using boolean flag variables and executed in the main `loop()` — a standard pattern for embedded MQTT applications.

---

## Known Limitations

| Limitation | Detail |
|---|---|
| RTC battery backup | Both boards use NTP for real-time clock. If WiFi is unavailable, time-dependent features (outdoor LED auto mode, MQ-2 time-of-day thresholds) fall back to safe defaults (LED off, standard thresholds) |
| MQ-2 specificity | MQ-2 is a broad-spectrum sensor — it responds to LPG, smoke, CO, and alcohol. It cannot identify which specific gas is present |
| Soil moisture calibration | The `SENSOR_DRY_VALUE` and `SENSOR_WET_VALUE` constants in Board 2 may need adjustment based on your specific soil type and sensor model |
| Single hotspot dependency | Both boards connect to the same WiFi network. If the hotspot is unavailable, all MQTT communication stops (auto-reconnect is implemented but requires network availability) |
| Browser storage | Dashboard history charts are stored in browser memory only — they reset when the page is refreshed |
| RFID UID hardcoded | Authorized card UIDs are hardcoded in firmware. Adding new cards requires reflashing Board 1 |

---

## License

This project is released under the [MIT License](LICENSE).

```
MIT License

Copyright (c) 2025 Amrita School of Engineering, Bengaluru

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

<p align="center">
Built with ESP32 · Arduino · MQTT · HiveMQ · Chart.js<br>
Amrita School of Engineering, Bengaluru — 2025
</p>
