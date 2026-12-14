# PRPWA Fall-Detection System — Arduino Flashing Guide

## Arduino IDE Upload Settings

| Setting | Value |
|:--|:--|
| **IDE Version** | Arduino IDE `2.3.11` (Windows) |
| **Board** | `ESP32 Dev Module` |
| **Board Package** | `esp32` by Espressif Systems **v3.0.7** |
| **Flash Mode** | `DIO` |
| **Flash Frequency** | `40MHz` |
| **Flash Size** | `4MB (32Mb)` |
| **Partition Scheme** | `Default 4MB with spiffs (1.2MB APP / 1.5MB SPIFFS)` |
| **Upload Speed** | `115200` |
| **Required Library** | `Adafruit MPU6050` (+ Adafruit BusIO / Unified Sensor — already installed) |

> [!IMPORTANT]
> Always use ESP32 Arduino Core **v3.0.7**. The ESP-NOW receive callback signature (`esp_now_recv_info_t`) is a Core v3.x API — **do NOT downgrade to v2.x** or the Node 2 sketch will fail to compile.

---

## Hardware Quick Reference

### Node 1 — Wearable Transmitter (38-pin ESP32-WROOM-32)
| Peripheral | GPIO |
|:--|:--|
| MPU-6050 SDA | GPIO 21 |
| MPU-6050 SCL | GPIO 22 |
| MPU-6050 Power | 3V3 / GND |
| SOS Push Button | GPIO 4 (10 kΩ pull-down → Active HIGH) |

### Node 2 — Room Alert Hub (38-pin ESP32-WROOM-32)
| Peripheral | GPIO |
|:--|:--|
| **Verified MAC** | `00:70:07:a3:23:b8` |
| HC-SR501 PIR OUT | GPIO 27 |
| Active Buzzer (+) | GPIO 25 |
| Red LED (+ 220 Ω) | GPIO 26 |
| Green LED (+ 220 Ω) | GPIO 33 |
| Reset Push Button | GPIO 14 (+ 10 kΩ) |

---

## 4-Step Testing Sequence

### Step 1 — Flash Node 2 First & Confirm Wiring
1. Open `Node2_RoomHub_Final/Node2_RoomHub_Final.ino` in Arduino IDE.
2. Select the correct COM port for Node 2, apply the upload settings above, and flash.
3. On boot (first 200 ms), the **Green LED, Red LED, and Buzzer all fire simultaneously** as a self-test.
   - If the Red LED does not light → check polarity / 220 Ω resistor on GPIO 26.
   - After 200 ms, only the Green LED stays ON (normal standby state).
4. Open Serial Monitor at **115200 baud** and confirm:
   ```
   === Node 2 Room Alert Hub (ESP-NOW + PIR + Alarm) ===
   Offline ESP-NOW mode locked to Channel 1.
   Node 2 MAC: 00:70:07:a3:23:b8
   Listening for FALL / SOS packets from Node 1...
   ```

---

### Step 2 — Flash Node 1 Serial Test & Calibrate Threshold
1. Open `Node1_ML_SerialTest/Node1_ML_SerialTest.ino` in Arduino IDE.
2. Flash to Node 1 and open Serial Monitor at **115200 baud**.
3. Wait ~2 seconds for the ring buffer to fill ("Filling initial 2.0s buffer..." message).
4. Run **5–10 simulated box drops** (hold the device at ~chest height, let it free-fall onto a cushion/foam pad):
   - Note the peak `prob=` values printed — these are your true positive fall probabilities.
   - Note the `prob=` values during normal activities (walking, sitting, shaking) — these are your ADL baseline.
5. Note the **inference latency** (`us` column) — expected ~200–800 µs on ESP32 at 240 MHz.
6. If the default `FALL_PROB_THRESHOLD = 0.9125f` causes missed detections, lower it to `0.85f` or `0.80f` by editing:
   ```cpp
   #define LIVE_FALL_THRESHOLD  0.85f   // in Node1_Wearable_Final.ino
   ```

---

### Step 3 — Flash Node 1 Final Firmware & Test End-to-End
1. Open `Node1_Wearable_Final/Node1_Wearable_Final.ino`.
2. Confirm `HOTSPOT_SSID = ""` for offline Channel 1 testing (no Wi-Fi required).
3. Flash to Node 1. Keep Node 2 powered. Open Node 1's Serial Monitor at 115200.
4. Test fall detection:
   - Simulate a box drop → Node 1 prints `>>> FALL DETECTED!` → Node 2 Red LED blinks + Buzzer sounds at 350 ms intervals.
5. Test SOS button:
   - Press GPIO 4 button → Node 1 prints `>>> SOS BUTTON TRIGGERED!` → Node 2 Red LED blinks + Buzzer sounds at rapid 150 ms intervals.
6. Test alarm reset:
   - Press the Reset button on Node 2 (GPIO 14) → Serial Monitor shows `[RESET PRESSED] Alarm cleared` → Green LED resumes.

> [!TIP]
> If ESP-NOW delivery fails ("Node 2 unreachable"), verify both boards are on the same channel (default: Channel 1 when `HOTSPOT_SSID = ""`), are within ~200 m line-of-sight, and that Node 2's MAC matches `{0x00, 0x70, 0x07, 0xA3, 0x23, 0xB8}`.

---

### Step 4 — Android App Integration (Wi-Fi + Cloud Backend)
1. Set `HOTSPOT_SSID` on **Node 1** (`Node1_Wearable_Final.ino`) to your mobile hotspot / router SSID.
2. Set `WIFI_SSID` and `WIFI_PASS` on **Node 2** (`Node2_RoomHub_Final.ino`) to the **same** network.
3. In `Node2_RoomHub_Final.ino`, locate the placeholder inside `pushAlertToAndroidApp()`:
   ```cpp
   // >>> PASTE WOKWI HTTP / FIREBASE / MQTT SEND CODE HERE <<<
   ```
   Paste your Firebase REST / HTTP POST / MQTT publish call there.
4. Re-flash both nodes and confirm the Serial Monitor shows `[APP HOOK] Ready to send ->` with the correct payload on each alert.

> [!NOTE]
> When both nodes join the same Wi-Fi network, Node 1 auto-scans for the SSID and locks its ESP-NOW radio to the same Wi-Fi channel (not necessarily Channel 1). Node 2 joins the same channel automatically via `WiFi.begin()`. No manual channel tuning is needed.

---

## File Tree

```
Arduino_Sketches/
├── README_FLASHING.md                   ← This file
├── Node1_ML_SerialTest/
│   ├── Node1_ML_SerialTest.ino          ← Threshold calibration / serial debug sketch
│   └── fall_model.h                     ← Edge-MLP (18-32-16-1) inference header
├── Node1_Wearable_Final/
│   ├── Node1_Wearable_Final.ino         ← Production wearable: Edge-MLP + SOS + ESP-NOW TX
│   └── fall_model.h                     ← Edge-MLP (18-32-16-1) inference header
└── Node2_RoomHub_Final/
    └── Node2_RoomHub_Final.ino          ← Production hub: ESP-NOW RX + PIR + Alarm + App hook
```
