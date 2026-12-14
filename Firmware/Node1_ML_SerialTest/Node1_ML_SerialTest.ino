// ============================================================================
// Sketch 1: Node 1 Standalone Edge-MLP Live Serial Test
// Board: ESP32 Dev Module (Core v3.0.7) | MPU-6050: SDA=21, SCL=22 | SOS: GPIO 4
// Purpose: Verify MPU-6050 readings, live Edge-MLP fall probability, threshold
//          calibration on simulated box drops, and ESP32 inference latency (us).
// ============================================================================
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include "fall_model.h"

#define I2C_SDA_PIN          21
#define I2C_SCL_PIN          22
#define SOS_BTN_PIN          4       // 10K pull-down resistor -> Active HIGH

// Tune this after 5-10 simulated box drops (0.9125f = F1-optimal; 0.80f-0.85f = higher sensitivity)
#define LIVE_FALL_THRESHOLD  FALL_PROB_THRESHOLD

static const uint32_t SAMPLE_PERIOD_US = 20000;    // Exact 50 Hz (20 ms)
static const int      STRIDE_SAMPLES   = 25;       // Run inference every 0.5 s
static const float    ACC_CLIP_MS2     = 78.4532f; // +-8g
static const float    GYR_CLIP_RADS    = 34.9066f; // +-2000 deg/s

Adafruit_MPU6050 mpu;

float    imuRing[FALL_WIN_LEN][6];
int      writeIdx         = 0;
int      samplesCollected = 0;
int      strideCounter    = 0;
uint32_t lastSampleUs     = 0;
uint32_t lastFallPrintMs  = 0;

static inline float clampf(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== Node 1 Edge-MLP (18-32-16-1) Live Serial Test ===");

  pinMode(SOS_BTN_PIN, INPUT); // External 10K pull-down resistor

  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
  Wire.setClock(400000); // 400 kHz Fast I2C keeps 50 Hz sampling crisp

  if (!mpu.begin()) {
    Serial.println("[ERROR] MPU-6050 not found on GPIO 21/22! Check wiring.");
    while (1) delay(500);
  }

  // Exact hardware signal contract matching training & preprocessing pipeline
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_2000_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);

  Serial.printf("MPU-6050 configured: +-8g, +-2000 deg/s, 21 Hz DLPF, 50 Hz sampling\n");
  Serial.printf("Threshold: %.4f | Filling initial 2.0s buffer...\n\n", LIVE_FALL_THRESHOLD);
  lastSampleUs = micros();
}

void loop() {
  // 1. Instant SOS button check
  if (digitalRead(SOS_BTN_PIN) == HIGH) {
    Serial.println(">>> [SOS BUTTON PRESSED on GPIO 4] <<<");
    delay(300);
  }

  // 2. Non-blocking exact 50 Hz sampling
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

  // 3. Run Edge-MLP every 0.5 seconds (25 new samples)
  strideCounter++;
  if (strideCounter < STRIDE_SAMPLES) {
    return;
  }
  strideCounter = 0;

  float feat[FALL_NUM_FEATURES];
  uint32_t t0 = micros();
  extract_fall_features_ring(imuRing, writeIdx, feat);
  float prob = predict_fall_prob(feat);
  uint32_t inferUs = micros() - t0;

  bool isFall = (prob >= LIVE_FALL_THRESHOLD);
  Serial.printf("prob=%.4f | accMax=%5.2f | accMin=%4.2f | tilt=%5.1f deg | postStd=%4.2f | %lu us",
                prob, feat[0], feat[1], feat[14], feat[15], (unsigned long)inferUs);

  if (isFall && (millis() - lastFallPrintMs > 3000)) {
    lastFallPrintMs = millis();
    Serial.println("  <<< [FALL DETECTED!]");
  } else {
    Serial.println(isFall ? "  [FALL]" : "  [ADL]");
  }
}
