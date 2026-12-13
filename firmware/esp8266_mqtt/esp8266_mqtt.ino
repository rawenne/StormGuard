// =====================================================================
//  StormGuard - ESP8266 NodeMCU firmware (VR & IoT project)
//  Drives: KS0029 button, LED (220 ohm), SG90 servo, HC-SR04, LCD 2004 (I2C, 3.3 V)
//  and an MH-FMD buzzer module. Talks to the Unity app on the Meta Quest 3
//  over Wi-Fi through an MQTT broker (topics home/...).
//
//  Libraries (Arduino IDE -> Library Manager):
//    - "MQTT" by Joel Gaehwiler            (provides MQTT.h, used in the course)
//    - "LiquidCrystal I2C" by Frank de Brabander
//  Board: esp8266 core -> "NodeMCU 1.0 (ESP-12E Module)"
// =====================================================================
#include <ESP8266WiFi.h>
#include <MQTT.h>
#include <Servo.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ---------- Settings to edit ----------
const char* WIFI_SSID     = "YOUR_WIFI_SSID";         // 2.4 GHz network
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_HOST     = "192.168.1.10";        // PC running Mosquitto, or "public.cloud.shiftr.io"
const int   MQTT_PORT     = 1883;
const char* MQTT_USER     = "";                    // shiftr.io public broker: "public"
const char* MQTT_PASS     = "";                    // shiftr.io public broker: "public"
const char* CLIENT_ID     = "stormguard-esp8266";
constexpr uint8_t LCD_ADDRESS = 0x27;              // or 0x3F, depending on the backpack

// ---------- Pins (GPIO numbers, not the D labels printed on the board) ----------
// GPIO0 (D3) and GPIO2 (D4) are left free: the board reads them at boot.
constexpr int BUTTON_PIN = 16; // D0 - KS0029 S (HIGH released, LOW pressed)
constexpr int LED_PIN    = 15; // D8 - LED through 220 ohm (must be LOW at boot)
constexpr int SERVO_PIN  = 14; // D5 - SG90 signal
constexpr int TRIG_PIN   = 12; // D6 - HC-SR04 Trig
constexpr int ECHO_PIN   = 13; // D7 - HC-SR04 Echo through 1k/2k divider
constexpr int BUZZER_PIN = 3;  // RX - MH-FMD I/O, serial runs TX-only
// MH-FMD = low-level trigger: LOW -> sound, HIGH -> silent. Power it from 3V3.
// LCD: SDA = GPIO4 (D2), SCL = GPIO5 (D1), VCC = 3V3

// ---------- Timing ----------
constexpr uint32_t DEBOUNCE_MS  = 30;
constexpr uint32_t DISTANCE_MS  = 300;     // about 3 readings per second
constexpr uint32_t ECHO_TIMEOUT = 25000UL; // microseconds (~4 m)

// ---------- Objects and state ----------
WiFiClient net;
MQTTClient mqtt(256);
LiquidCrystal_I2C lcd(LCD_ADDRESS, 20, 4);
Servo shutter;

bool rawState = HIGH, stableState = HIGH;
uint32_t changedAt = 0, lastDistanceAt = 0;

// Actions received from Unity are stored here and run in loop(),
// because the MQTT library should not do long work inside its callback.
volatile int pendingSound = 0;  // 0 none, 1 beep, 2 win, 3 alarm

// ---------------------------------------------------------------------
void writeLcdLine(int row, String text) {
  if (text.length() > 20) text = text.substring(0, 20);
  while (text.length() < 20) text += ' ';
  lcd.setCursor(0, row);
  lcd.print(text);
}

// Stop the sound and keep the MH-FMD silent (its I/O must stay HIGH)
void buzzerOff() {
  noTone(BUZZER_PIN);
  digitalWrite(BUZZER_PIN, HIGH);
}

void playBeep() {
  tone(BUZZER_PIN, 1500);
  delay(80);
  buzzerOff();
}

void playWin() {
  const int notes[] = {523, 659, 784, 1047};  // C5 E5 G5 C6
  for (int i = 0; i < 4; i++) {
    tone(BUZZER_PIN, notes[i]);
    delay(180);
  }
  buzzerOff();
}

void playAlarm() {
  for (int i = 0; i < 4; i++) {
    tone(BUZZER_PIN, 880);
    delay(170);
    tone(BUZZER_PIN, 440);
    delay(170);
  }
  buzzerOff();
}

// ---------------------------------------------------------------------
// HC-SR04: distance in cm, median of 5 readings, -1 if no echo
// ---------------------------------------------------------------------
long readDistanceOnce() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long us = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT);
  if (us == 0) return -1;
  return (long)(us * 0.034 / 2.0 + 0.5);  // distance = speed x time / 2
}

long readDistanceMedian() {
  long values[5];
  int count = 0;
  for (int i = 0; i < 5; i++) {
    long d = readDistanceOnce();
    if (d > 0) values[count++] = d;
    delay(5);
  }
  if (count == 0) return -1;
  for (int i = 1; i < count; i++) {  // insertion sort
    long key = values[i];
    int j = i - 1;
    while (j >= 0 && values[j] > key) {
      values[j + 1] = values[j];
      j--;
    }
    values[j + 1] = key;
  }
  return values[count / 2];
}

// ---------------------------------------------------------------------
// Messages from Unity (subscribed topics)
// ---------------------------------------------------------------------
void messageReceived(String &topic, String &payload) {
  payload.trim();
  Serial.println("<- " + topic + " : " + payload);

  if (topic == "home/light") {
    digitalWrite(LED_PIN, payload == "ON" ? HIGH : LOW);
  } else if (topic == "home/shutter") {
    shutter.write(payload == "CLOSE" ? 90 : 0);
  } else if (topic == "home/buzzer") {
    if (payload == "BEEP") pendingSound = 1;
    else if (payload == "WIN") pendingSound = 2;
    else if (payload == "ALARM") pendingSound = 3;
  } else if (topic == "home/lcd/1") {
    writeLcdLine(0, payload);
  } else if (topic == "home/lcd/2") {
    writeLcdLine(1, payload);
  }
}

// ---------------------------------------------------------------------
void connectWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  writeLcdLine(1, "Wi-Fi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.print("\nWi-Fi OK, IP: ");
  Serial.println(WiFi.localIP());
}

void connectMqtt() {
  writeLcdLine(1, "Broker...");
  while (!mqtt.connect(CLIENT_ID, MQTT_USER, MQTT_PASS)) {
    delay(1000);
    Serial.print("m");
  }
  mqtt.subscribe("home/light");
  mqtt.subscribe("home/shutter");
  mqtt.subscribe("home/buzzer");
  mqtt.subscribe("home/lcd/1");
  mqtt.subscribe("home/lcd/2");
  Serial.println("\nMQTT connected");
  writeLcdLine(1, "Waiting for VR...");
}

// ---------------------------------------------------------------------
void setup() {
  // Serial in TX-only mode so that GPIO3 (RX) is free for the buzzer
  Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, HIGH);  // MH-FMD silent at start

  pinMode(BUTTON_PIN, INPUT);  // KS0029 drives the line itself
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);

  shutter.attach(SERVO_PIN, 500, 2400);
  shutter.write(0);  // shutter open at start

  Wire.begin(4, 5);  // SDA, SCL
  lcd.init();
  lcd.backlight();
  writeLcdLine(0, "StormGuard");

  rawState = stableState = digitalRead(BUTTON_PIN);
  changedAt = millis();

  connectWifi();
  mqtt.begin(MQTT_HOST, MQTT_PORT, net);
  mqtt.onMessage(messageReceived);
  connectMqtt();
}

void loop() {
  mqtt.loop();
  delay(10);  // keeps Wi-Fi stable on the ESP8266

  if (!mqtt.connected()) {
    connectWifi();
    connectMqtt();
  }

  // Sounds requested by Unity
  if (pendingSound != 0) {
    int s = pendingSound;
    pendingSound = 0;
    if (s == 1) playBeep();
    else if (s == 2) playWin();
    else if (s == 3) playAlarm();
  }

  uint32_t now = millis();

  // Doorbell: publish once per press (debounced)
  bool reading = digitalRead(BUTTON_PIN);
  if (reading != rawState) {
    rawState = reading;
    changedAt = now;
  }
  if (now - changedAt >= DEBOUNCE_MS && stableState != rawState) {
    stableState = rawState;
    if (stableState == LOW) {
      mqtt.publish("home/bell", "PRESS");
      Serial.println("-> home/bell : PRESS");
    }
  }

  // Visitor distance, about 3 times per second
  if (now - lastDistanceAt >= DISTANCE_MS) {
    lastDistanceAt = now;
    long cm = readDistanceMedian();
    if (cm > 0) mqtt.publish("home/door/distance", String(cm));
  }
}
