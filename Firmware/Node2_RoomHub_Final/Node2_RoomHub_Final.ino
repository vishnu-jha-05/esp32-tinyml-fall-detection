// ============================================================================
// Sketch 3: Node 2 Room Alert Receiver Hub (ESP-NOW + PIR + CarePulse MQTT)
// Board: ESP32 Dev Module (Core v3.0.7) | Actual MAC: 20:9B:A9:61:C3:D0
// Pins : PIR=27 | Active Buzzer=25 | Red LED=26 | Green LED=33 | Reset Btn=14
// ============================================================================
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <PubSubClient.h>

// -------- USER CONFIG (2.4 GHz Wi-Fi Hotspot) --------
const char* WIFI_SSID   = "123456789";
const char* WIFI_PASS   = "023412A2";
const char* MQTT_BROKER = "broker.hivemq.com";
const int   MQTT_PORT   = 1883;

const char* TOPIC_ALERT   = "vishnu_fall_2026/alert";
const char* TOPIC_STATUS  = "vishnu_fall_2026/status";
const char* TOPIC_COMMAND = "vishnu_fall_2026/command";

#define PIR_PIN            27
#define BUZZER_PIN         25
#define RED_LED_PIN        26
#define GREEN_LED_PIN      33
#define RESET_BTN_PIN      14
#define RESET_ACTIVE_STATE HIGH

// Shared ESP-NOW payload (must match Node 1 byte-for-byte)
enum AlertType : uint8_t {
  ALERT_NONE = 0,
  ALERT_FALL = 1,
  ALERT_SOS  = 2
};

typedef struct __attribute__((packed)) {
  uint8_t  alertType;
  uint32_t seqId;
  float    fallProb;
  float    peakAccMs2;
  float    tiltChangeDeg;
} AlertPacket;

// Thread-safe dual-core handoff from ESP-NOW callback (Core 0) to loop() (Core 1)
portMUX_TYPE  rxMux         = portMUX_INITIALIZER_UNLOCKED;
volatile bool newPacketFlag = false;
AlertPacket   rxBuffer;

WiFiClient   espClient;
PubSubClient mqtt(espClient);

bool      alarmActive      = false;
AlertType activeType       = ALERT_NONE;
uint32_t  lastBlinkMs      = 0;
bool      blinkState       = false;
uint32_t  lastResetMs      = 0;
uint32_t  lastPirPublishMs = 0;
int       lastPublishedPir = -1;

// ESP32 Arduino Core 3.0.7 receive callback
void onEspNowRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(AlertPacket)) {
    portENTER_CRITICAL(&rxMux);
    memcpy(&rxBuffer, incomingData, sizeof(AlertPacket));
    newPacketFlag = true;
    portEXIT_CRITICAL(&rxMux);
  }
}

void setNormalState() {
  alarmActive = false;
  activeType  = ALERT_NONE;
  digitalWrite(GREEN_LED_PIN, HIGH);
  digitalWrite(RED_LED_PIN,   LOW);
  digitalWrite(BUZZER_PIN,    LOW);
}

// Publish live PIR motion status to CarePulse OccupancyCard
void publishPirStatus(bool force) {
  if (!mqtt.connected()) return;
  int pirVal = (digitalRead(PIR_PIN) == HIGH) ? 1 : 0;
  uint32_t now = millis();

  if (force || pirVal != lastPublishedPir || (now - lastPirPublishMs >= 2000)) {
    lastPublishedPir = pirVal;
    lastPirPublishMs = now;
    char payload[64];
    snprintf(payload, sizeof(payload), "{\"pir\":%d,\"room\":\"%s\"}",
             pirVal, pirVal ? "MOVING" : "STILL");
    mqtt.publish(TOPIC_STATUS, payload);
  }
}

// Publish Fall / SOS / Normal + Edge-MLP Telemetry to CarePulse
void pushAlertToAndroidApp(AlertType type, float prob, float accMax, float tiltDeg, bool pirMotion) {
  if (!mqtt.connected()) {
    Serial.println("[APP HOOK] MQTT disconnected (local alarm still active).");
    return;
  }

  if (type == ALERT_NONE) {
    mqtt.publish(TOPIC_ALERT, "NORMAL");
    publishPirStatus(true);
    Serial.println("[APP HOOK] Published NORMAL clear to CarePulse.");
    return;
  }

  const char* statusStr = (type == ALERT_FALL) ? "FALL" : "SOS";
  float gForce = accMax / 9.80665f; // Convert m/s^2 to g for TelemetryCard
  int pirVal = pirMotion ? 1 : 0;

  char jsonPayload[180];
  snprintf(jsonPayload, sizeof(jsonPayload),
           "{\"type\":\"%s\",\"g\":%.2f,\"prob\":%.4f,\"acc_ms2\":%.2f,\"tilt\":%.1f,\"pir\":%d,\"room\":\"%s\"}",
           statusStr, gForce, prob, accMax, tiltDeg, pirVal, pirMotion ? "MOVING" : "STILL");

  mqtt.publish(TOPIC_ALERT, jsonPayload);
  Serial.printf("[APP HOOK] Published -> %s\n", jsonPayload);
}

// Handle remote "ACK" when user taps ACKNOWLEDGE / CLEAR ALERT in CarePulse
void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  msg.trim();

  if (String(topic) == TOPIC_COMMAND && msg.equalsIgnoreCase("ACK")) {
    Serial.println(">>> [REMOTE APP ACK] Alarm cleared from CarePulse app.");
    setNormalState();
    pushAlertToAndroidApp(ALERT_NONE, 0.0f, 0.0f, 0.0f, digitalRead(PIR_PIN) == HIGH);
  }
}

void reconnectMqtt() {
  if (WiFi.status() != WL_CONNECTED) return;
  static uint32_t lastAttemptMs = 0;
  if (millis() - lastAttemptMs < 3000) return;
  lastAttemptMs = millis();

  String clientId = "CarePulse_Node2_" + String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.printf("[MQTT] Connecting to %s...", MQTT_BROKER);
  if (mqtt.connect(clientId.c_str())) {
    Serial.println(" connected!");
    mqtt.subscribe(TOPIC_COMMAND);
    publishPirStatus(true);
  } else {
    Serial.printf(" failed (rc=%d), retrying in 3s\n", mqtt.state());
  }
}

void setup() {
  Serial.begin(115200);
  delay(400);
  Serial.println("\n=== Node 2 Room Alert Hub (ESP-NOW + PIR + CarePulse MQTT) ===");

  pinMode(PIR_PIN,       INPUT);
  pinMode(BUZZER_PIN,    OUTPUT);
  pinMode(RED_LED_PIN,   OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(RESET_BTN_PIN, (RESET_ACTIVE_STATE == LOW) ? INPUT_PULLUP : INPUT);

  // Brief startup LED/buzzer self-test
  digitalWrite(GREEN_LED_PIN, HIGH);
  digitalWrite(RED_LED_PIN,   HIGH);
  digitalWrite(BUZZER_PIN,    HIGH);
  delay(200);
  setNormalState();

  // 1. Setup Wi-Fi (Core 3.0.7 STA fix) + Disable Power Save for ESP-NOW
  WiFi.mode(WIFI_STA);
  WiFi.STA.begin();
  delay(200);
  esp_wifi_set_ps(WIFI_PS_NONE);
  WiFi.setAutoReconnect(true);

  if (strlen(WIFI_SSID) > 0) {
    Serial.printf("Connecting to Wi-Fi '%s'", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0 < 15000)) {
      delay(300);
      Serial.print(".");
    }
    Serial.println();
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("Wi-Fi Connected! IP: %s | Channel: %d\n",
                    WiFi.localIP().toString().c_str(), WiFi.channel());
    } else {
      Serial.println("[WARN] Wi-Fi failed; locking offline ESP-NOW to Channel 1.");
      WiFi.disconnect();
      esp_wifi_set_promiscuous(true);
      esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
      esp_wifi_set_promiscuous(false);
    }
  } else {
    WiFi.disconnect();
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(false);
    Serial.println("Offline ESP-NOW mode locked to Channel 1.");
  }

  Serial.printf("Node 2 MAC: %s\n", WiFi.macAddress().c_str());

  // 2. Setup MQTT Client
  mqtt.setBufferSize(512);
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);

  // 3. Initialize ESP-NOW Receiver
  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERROR] esp_now_init() failed!");
    while (1) delay(500);
  }
  esp_now_register_recv_cb(onEspNowRecv);

  Serial.println("Ready: Listening for ESP-NOW & streaming PIR to CarePulse...\n");
}

void loop() {
  uint32_t nowMs = millis();

  // 1. Keep MQTT alive (non-blocking)
  if (WiFi.status() == WL_CONNECTED) {
    if (!mqtt.connected()) reconnectMqtt();
    else mqtt.loop();
  }

  // 2. Stream live PIR state changes & 2s heartbeat to CarePulse
  publishPirStatus(false);

  // 3. Handle incoming ESP-NOW Alert Packet
  bool hasPacket = false;
  AlertPacket pkt;
  portENTER_CRITICAL(&rxMux);
  if (newPacketFlag) {
    pkt = rxBuffer;
    newPacketFlag = false;
    hasPacket = true;
  }
  portEXIT_CRITICAL(&rxMux);

  if (hasPacket) {
    bool pirMotion = (digitalRead(PIR_PIN) == HIGH);
    activeType  = (AlertType)pkt.alertType;
    alarmActive = (activeType == ALERT_FALL || activeType == ALERT_SOS);

    if (alarmActive) {
      digitalWrite(GREEN_LED_PIN, LOW);
      blinkState  = true;
      lastBlinkMs = nowMs;
      digitalWrite(RED_LED_PIN, HIGH);
      digitalWrite(BUZZER_PIN,  HIGH);

      Serial.println("===================================================");
      Serial.printf("ALERT RECEIVED: %s (seq=%lu)\n",
                    (activeType == ALERT_FALL ? "FALL DETECTED" : "MANUAL SOS"),
                    (unsigned long)pkt.seqId);
      Serial.printf("  ML Prob: %.4f | Peak Acc: %.2f m/s^2 | Tilt: %.1f deg\n",
                    pkt.fallProb, pkt.peakAccMs2, pkt.tiltChangeDeg);
      Serial.printf("  Room PIR Motion (GPIO 27): %s\n",
                    pirMotion ? "MOVEMENT DETECTED" : "NO MOVEMENT (STILL)");
      Serial.println("===================================================");

      pushAlertToAndroidApp(activeType, pkt.fallProb, pkt.peakAccMs2, pkt.tiltChangeDeg, pirMotion);
    }
  }

  // 4. Drive Alarm Pattern (FALL = 350 ms pulse, SOS = rapid 150 ms pulse)
  if (alarmActive) {
    uint32_t interval = (activeType == ALERT_SOS) ? 150 : 350;
    if (nowMs - lastBlinkMs >= interval) {
      lastBlinkMs = nowMs;
      blinkState  = !blinkState;
      digitalWrite(RED_LED_PIN, blinkState ? HIGH : LOW);
      digitalWrite(BUZZER_PIN,  blinkState ? HIGH : LOW);
    }
  }

  // 5. Physical Reset Push Button (GPIO 14) -> Clear Alarm & Sync CarePulse
  if (digitalRead(RESET_BTN_PIN) == RESET_ACTIVE_STATE && (nowMs - lastResetMs > 400)) {
    lastResetMs = nowMs;
    if (alarmActive) {
      Serial.println(">>> [RESET PRESSED] Alarm cleared. Returning to NORMAL monitoring.");
      setNormalState();
      pushAlertToAndroidApp(ALERT_NONE, 0.0f, 0.0f, 0.0f, digitalRead(PIR_PIN) == HIGH);
    }
  }
}