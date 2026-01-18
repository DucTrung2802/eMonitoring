#include <Wire.h>
#include <PZEM004Tv30.h>
#include <LiquidCrystal_I2C.h>
#include <HardwareSerial.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include "time.h"
#include <ArduinoJson.h>

// ===== Wi-Fi configuration =====
const char* ssid = "trungdeptrai";
const char* password = "88888888";

// ===== MQTT configuration =====
const char* mqtt_server = "172.20.10.4";
WiFiClient espClient;
PubSubClient client(espClient);

// ===== PZEM004T pins =====
int pzemRxPin = 19;
int pzemTxPin = 5;
PZEM004Tv30 pzem(Serial2, pzemRxPin, pzemTxPin);

// ===== LCD 16x2 I2C =====
LiquidCrystal_I2C lcd(0x27,16,2);

// ===== Alert pins =====
#define LED_WARN 4
#define BUZZER_PIN 4

// ===== Data reading interval =====
long lastRead = 0;
const int readInterval = 2000; // 2 seconds

// ===== Thresholds (default) =====
float currentThreshold = 5.0;
float powerThreshold   = 1000.0;
float voltageThreshold = 250.0;

// ===== Short blinking alert =====
const int ALERT_INTERVAL = 50; // ms
unsigned long lastAlert = 0;
bool alertState = false;

// ===== Device ID =====
String deviceId = "ESP32_1";

// ===== NTP time configuration =====
const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = 7*3600; // UTC+7
const int   daylightOffset_sec = 0;

// ===== Connect to Wi-Fi =====
void setup_wifi() {
  Serial.print("Connecting to Wi-Fi");
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWi-Fi connected, IP: " + WiFi.localIP().toString());
}

// ===== MQTT callback =====
void callback(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  Serial.println("[MQTT] Received: " + msg);

  // Parse JSON payload
  StaticJsonDocument<200> doc;
  DeserializationError error = deserializeJson(doc, msg);
  if (error) {
    Serial.println("JSON parse error");
    return;
  }

  // Update thresholds
  if (doc.containsKey("CURRENT_THRESHOLD")) {
    currentThreshold = doc["CURRENT_THRESHOLD"].as<float>();
  }
  if (doc.containsKey("POWER_THRESHOLD")) {
    powerThreshold = doc["POWER_THRESHOLD"].as<float>();
  }
  if (doc.containsKey("VOLTAGE_THRESHOLD")) {
    voltageThreshold = doc["VOLTAGE_THRESHOLD"].as<float>();
  }

  // Print updated thresholds
  Serial.printf("[Threshold Updated] CURRENT: %.2f, POWER: %.2f, VOLTAGE: %.2f\n",
                currentThreshold, powerThreshold, voltageThreshold);
}

// ===== Connect to MQTT =====
void reconnect_mqtt() {
  while (!client.connected()) {
    Serial.print("Connecting to MQTT...");
    if (client.connect("ESP32_PZEM_Client")) {
      Serial.println("connected");
      client.subscribe("factory/threshold/ESP32_1"); // Subscribe topic for threshold updates
    } else {
      Serial.print("failed, rc=");
      Serial.print(client.state());
      Serial.println(" try again in 2s");
      delay(2000);
    }
  }
}

// ===== Get timestamp HH:MM:SS =====
String getTimeStamp() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) return "00:00:00";
  char buf[10];
  strftime(buf, sizeof(buf), "%H:%M:%S", &timeinfo);
  return String(buf);
}

void setup() {
  Serial.begin(115200);

  Serial2.begin(9600, SERIAL_8N1, pzemRxPin, pzemTxPin);
  delay(100);

  Wire.begin(13, 27);
  lcd.init();
  lcd.backlight();
  lcd.print("Power Monitoring");

  pinMode(LED_WARN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(LED_WARN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  setup_wifi();

  client.setServer(mqtt_server, 1883);
  client.setCallback(callback); // Set MQTT callback

  // Configure NTP time
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
}

void loop() {
  if (!client.connected()) reconnect_mqtt();
  client.loop();

  unsigned long nowMillis = millis();

  // ===== Read PZEM data =====
  if (nowMillis - lastRead >= readInterval) {
    lastRead = nowMillis;

    float voltage = pzem.voltage();
    float current = pzem.current();
    float power   = pzem.power();
    float energy  = pzem.energy();
    float pf      = pzem.pf();

    if (isnan(voltage)) {
      lcd.setCursor(0,1);
      lcd.print("PZEM Disconnected!");
      return;
    }

    // ===== Check Type 1 anomaly with updated thresholds =====
    bool abnormal1 = (current > currentThreshold || power > powerThreshold || voltage > voltageThreshold);

    // ===== Short blinking alert =====
    if (abnormal1) {
      if (nowMillis - lastAlert >= ALERT_INTERVAL) {
        lastAlert = nowMillis;
        alertState = !alertState;
        digitalWrite(LED_WARN, alertState ? HIGH : LOW);
        digitalWrite(BUZZER_PIN, alertState ? HIGH : LOW);
      }
    } else {
      alertState = false;
      digitalWrite(LED_WARN, LOW);
      digitalWrite(BUZZER_PIN, LOW);
    }

    // ===== Display on LCD =====
    lcd.setCursor(0,0);
    lcd.printf("P:%.1fW PF:%.2f  ", power, pf);
    lcd.setCursor(0,1);
    lcd.printf("V:%.0f I:%.2fA", voltage, current);

    // ===== Print to Serial =====
    Serial.printf("[%s] V:%.0fV I:%.2fA P:%.1fW PF:%.2f E:%.3f kWh Ab1:%s\n",
                  getTimeStamp().c_str(), voltage, current, power, pf, energy, abnormal1 ? "YES" : "NO");

    // ===== Send MQTT (realtime every 2s) =====
    String payload = "{";
    payload += "\"deviceId\":\"" + deviceId + "\","; 
    payload += "\"timestamp\":\"" + getTimeStamp() + "\","; 
    payload += "\"voltage\":" + String(voltage, 2) + ",";
    payload += "\"current\":" + String(current, 2) + ",";
    payload += "\"power\":" + String(power, 1) + ",";
    payload += "\"energy\":" + String(energy, 3) + ",";
    payload += "\"pf\":" + String(pf, 2) + ",";
    payload += "\"abnormal1\":" + String(abnormal1 ? "true" : "false");
    payload += "}";
    client.publish("factory/energy", payload.c_str());
  }
}
