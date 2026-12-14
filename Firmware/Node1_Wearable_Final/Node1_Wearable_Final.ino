// ============================================================================
// Sketch 2: Node 1 Final Wearable Transmitter (Edge-MLP + SOS + ESP-NOW)
// Board: ESP32 Dev Module (Core v3.0.7) | Actual MAC: 00:70:07:A3:23:B8
// Pins : MPU-6050 SDA=21, SCL=22 | SOS Push Button=GPIO 4 (10K pull-down)
// Peer : Node 2 Actual MAC = 20:9B:A9:61:C3:D0
// ============================================================================
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include "fall_model.h"

// -------- USER CONFIG --------
// Matches Node 2's 2.4 GHz Wi-Fi hotspot so ESP-NOW locks onto the exact same channel
const char* HOTSPOT_SSID = "123456789";

// Verified Node 2 MAC Address: 20:9B:A9:61:C3:D0
uint8_t NODE2_MAC[6] = {0x20, 0x9B, 0xA9, 0x61, 0xC3, 0xD0};

#define I2C_SDA_PIN          21
#define I2C_SCL_PIN          22
#define SOS_BTN_PIN          4                   // 10K pull-down -> HIGH when pressed
#define LIVE_FALL_THRESHOLD  FALL_PROB_THRESHOLD // 0.9125f (lower to ~0.85f if soft drops miss)
#define FALL_COOLDOWN_MS     5000                // Prevent duplicate alerts from same fall
#define SOS_DEBOUNCE_MS      600

// Shared ESP-NOW payload (must match Node 2 byte-for-byte)
enum AlertType : uint8_t {
  ALERT_NONE = 0,
  ALERT_FALL = 1,
  ALERT_SOS  = 2
};

typedef struct __attribute__((packed)) {
  uint8_t  alertType;     // 1 = FALL, 2 = SOS
  uint32_t seqId;         // Incrementing packet sequence number
  float    fallProb;      // Edge-MLP probability (0.0 - 1.0; 1.0 for SOS)
  float    peakAccMs2;    // Peak resultant acceleration (m/s^2)
  float    tiltChangeDeg; // Pre-to-post gravity vector angle shift (deg)
} AlertPacket;

static const uint32_t SAMPLE_PERIOD_US = 20000;    // 50 Hz
static const int      STRIDE_SAMPLES   = 25;       // 0.5 s inference stride
static const float    ACC_CLIP_MS2     = 78.4532f; // +-8g
static const float    GYR_CLIP_RADS    = 34.9066f; // +-2000 deg/s

Adafruit_MPU6050 mpu;
float    imuRing[FALL_WIN_LEN][6];
int      writeIdx         = 0;
int      samplesCollected = 0;
int      strideCounter    = 0;
uint32_t lastSampleUs     = 0;
uint32_t lastFallAlertMs  = 0;
uint32_t lastSosAlertMs   = 0;
uint32_t packetSeq        = 0;
bool     lastSosState     = LOW;

volatile bool lastSendDone = false;
volatile bool lastSendOk   = false;

static inline float clampf(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// ESP32 Arduino Core 3.0.7 (ESP-IDF 5.1) send callback
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
void onEspNowSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
#else
void onEspNowSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
#endif
  lastSendOk   = (status == ESP_NOW_SEND_SUCCESS);
  lastSendDone = true;
}

int32_t findWiFiChannel(const char* ssid) {
  if (ssid == nullptr || strlen(ssid) == 0) return 1;
  Serial.printf("Scanning for 2.4 GHz Wi-Fi SSID '%s' to match Node 2 channel...\n", ssid);
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; ++i) {
    if (WiFi.SSID(i) == ssid) {
      int32_t ch = WiFi.channel(i);
      WiFi.scanDelete();
      return ch;
    }
  }
  WiFi.scanDelete();
  Serial.println("[WARN] SSID not found; defaulting to ESP-NOW Channel 1.");
  return 1;
}

bool sendAlertWithRetry(AlertType type, float prob, float accMax, float tiltDeg) {
  AlertPacket pkt;
  pkt.alertType     = (uint8_t)type;
  pkt.seqId         = ++packetSeq;
  pkt.fallProb      = prob;
  pkt.peakAccMs2    = accMax;
  pkt.tiltChangeDeg = tiltDeg;

  for (int attempt = 1; attempt <= 3; ++attempt) {
    lastSendDone = false;
    lastSendOk   = false;
    esp_err_t res = esp_now_send(NODE2_MAC, (uint8_t*)&pkt, sizeof(pkt));
    if (res == ESP_OK) {
      uint32_t t0 = millis();
      while (!lastSendDone && (millis() - t0 < 120)) {
        delay(2);
      }
      if (lastSendOk) {
        Serial.printf("[ESP-NOW OK] Sent %s (seq=%lu, prob=%.3f, attempt=%d)\n",
                      (type == ALERT_FALL ? "FALL" : "SOS"),
                      (unsigned long)pkt.seqId, prob, attempt);
        return true;
      }
    }
    Serial.printf("[ESP-NOW RETRY %d/3] Delivery failed (err=%d)\n", attempt, res);
    delay(40);
  }
  Serial.println("[ESP-NOW FAIL] Node 2 unreachable. Check power/channel/MAC.");
  return false;
}

void setup() {
  Serial.begin(115200);
  delay(400);
  Serial.println("\n=== Node 1 Wearable Fall-Detection + SOS (Edge-MLP) ===");

  pinMode(SOS_BTN_PIN, INPUT);

  // 1. Initialize MPU-6050 (100 kHz I2C for reliable dual-breadboard wiring)
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
  Wire.setClock(100000);
  if (!mpu.begin()) {
    Serial.println("[ERROR] MPU-6050 init failed! Check GPIO 21/22 and WHO_AM_I (0x70).");
    while (1) delay(500);
  }
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_2000_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);

  // 2. Initialize Wi-Fi Station (Core 3.0.7 STA fix) & Lock ESP-NOW Channel
  WiFi.mode(WIFI_STA);
  WiFi.STA.begin();
  delay(200);
  esp_wifi_set_ps(WIFI_PS_NONE);

  int32_t ch = findWiFiChannel(HOTSPOT_SSID);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  Serial.printf("Node 1 MAC: %s | Locked ESP-NOW Channel: %ld\n",
                WiFi.macAddress().c_str(), (long)ch);

  // 3. Initialize ESP-NOW & Register Node 2 Peer
  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERROR] esp_now_init() failed!");
    while (1) delay(500);
  }
  esp_now_register_send_cb(onEspNowSent);

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, NODE2_MAC, 6);
  peerInfo.channel = 0; // 0 = use currently locked Wi-Fi channel
  peerInfo.encrypt = false;
  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("[ERROR] Failed to add Node 2 ESP-NOW peer!");
    while (1) delay(500);
  }

  Serial.printf("Ready! Threshold=%.4f. Filling 2.0s IMU buffer...\n", LIVE_FALL_THRESHOLD);
  lastSampleUs = micros();
}

void loop() {
  uint32_t nowMs = millis();

  // 1. Instant SOS Button Override (rising edge + debounce)
  bool sosNow = (digitalRead(SOS_BTN_PIN) == HIGH);
  if (sosNow && !lastSosState && (nowMs - lastSosAlertMs > SOS_DEBOUNCE_MS)) {
    lastSosAlertMs = nowMs;
    Serial.println(">>> SOS BUTTON TRIGGERED! <<<");
    sendAlertWithRetry(ALERT_SOS, 1.0f, 0.0f, 0.0f);
    lastSampleUs = micros(); // Resync 50 Hz clock cleanly after TX
  }
  lastSosState = sosNow;

  // 2. Exact 50 Hz MPU-6050 Sampling
  uint32_t nowUs = micros();
  if ((uint32_t)(nowUs - lastSampleUs) < SAMPLE_PERIOD_US) {
    return;
  }
  lastSampleUs += SAMPLE_PERIOD_US;
  if ((uint32_t)(nowUs - lastSampleUs) > SAMPLE_PERIOD_US * 3) {
    lastSampleUs = nowUs;
  }

  sensors_event_t a, g, temp;
  mpu.getEvent(&a, &g, &temp);

  imuRing[writeIdx][0] = clampf(a.acceleration.x, -ACC_CLIP_MS2,  ACC_CLIP_MS2);
  imuRing[writeIdx][1] = clampf(a.acceleration.y, -ACC_CLIP_MS2,  ACC_CLIP_MS2);
  imuRing[writeIdx][2] = clampf(a.acceleration.z, -ACC_CLIP_MS2,  ACC_CLIP_MS2);
  imuRing[writeIdx][3] = clampf(g.gyro.x,         -GYR_CLIP_RADS, GYR_CLIP_RADS);
  imuRing[writeIdx][4] = clampf(g.gyro.y,         -GYR_CLIP_RADS, GYR_CLIP_RADS);
  imuRing[writeIdx][5] = clampf(g.gyro.z,         -GYR_CLIP_RADS, GYR_CLIP_RADS);

  writeIdx = (writeIdx + 1) % FALL_WIN_LEN;
  if (samplesCollected < FALL_WIN_LEN) {
    samplesCollected++;
    return;
  }

  // 3. Edge-MLP Inference every 0.5 s (25 samples)
  strideCounter++;
  if (strideCounter < STRIDE_SAMPLES) {
    return;
  }
  strideCounter = 0;

  float feat[FALL_NUM_FEATURES];
  extract_fall_features_ring(imuRing, writeIdx, feat);
  float prob = predict_fall_prob(feat);

  if (prob >= LIVE_FALL_THRESHOLD && (nowMs - lastFallAlertMs > FALL_COOLDOWN_MS)) {
    lastFallAlertMs = nowMs;
    Serial.printf(">>> FALL DETECTED! prob=%.4f | accMax=%.2f m/s^2 | tilt=%.1f deg\n",
                  prob, feat[0], feat[14]);
    sendAlertWithRetry(ALERT_FALL, prob, feat[0], feat[14]);
    lastSampleUs = micros();
  }
}