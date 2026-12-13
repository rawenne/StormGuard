// =====================================================================
//  StormGuard - ESP32 firmware (VR & IoT project)
//  One ESP32 drives: KS0029 button, LED, SG90 servo, HC-SR04,
//  LCD 2004 (I2C) and a passive buzzer.
//  It talks to the Unity app on the Meta Quest 3 over Bluetooth Classic
//  (Serial Port Profile), with one text command per line ending in '\n'.
//
//  SIMULATION = 1 -> Wokwi simulation: no Bluetooth, commands are typed
//                    in the Serial Monitor; the button uses INPUT_PULLUP.
//  SIMULATION = 0 -> real board: Bluetooth Classic + KS0029 module.
// =====================================================================
#define SIMULATION 1

#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>   // library "LiquidCrystal I2C" (Frank de Brabander)
#include <ESP32Servo.h>          // library "ESP32Servo"

#if !SIMULATION
#include "BluetoothSerial.h"     // bundled with the esp32 core (Espressif 3.x)
#if !defined(CONFIG_BT_ENABLED) || !defined(CONFIG_BLUEDROID_ENABLED) || !defined(CONFIG_BT_SPP_ENABLED)
#error "This project requires an original ESP32 with Bluetooth Classic SPP enabled."
#endif
BluetoothSerial BTSerial;
#endif

// ---------- Settings ----------
const char* DEVICE_NAME = "StormGuard_ESP32";  // must match DeviceName in Unity
constexpr uint8_t LCD_ADDRESS = 0x27;          // 0x27 in Wokwi; real backpacks: 0x27 or 0x3F

// ---------- Pins (same as the course labs) ----------
constexpr int BUTTON_PIN = 27;  // KS0029 S   (Lab A)
constexpr int LED_PIN    = 26;  // LED + 330 ohm (Lab A)
constexpr int SERVO_PIN  = 13;  // SG90 signal (Servo lab)
constexpr int TRIG_PIN   = 5;   // HC-SR04 Trig (HC-SR04 lab)
constexpr int ECHO_PIN   = 18;  // HC-SR04 Echo, through 1k/2k divider on the real board
constexpr int BUZZER_PIN = 25;  // passive buzzer
constexpr int SDA_PIN    = 21;  // LCD I2C (through a level shifter on the real board)
constexpr int SCL_PIN    = 22;

// ---------- Timing ----------
constexpr uint32_t DEBOUNCE_MS   = 30;   // button must stay stable this long
constexpr uint32_t DISTANCE_MS   = 300;  // send the distance about 3 times per second
constexpr uint32_t ECHO_TIMEOUT  = 25000UL; // microseconds (~4 m)

// ---------- Objects and state ----------
LiquidCrystal_I2C lcd(LCD_ADDRESS, 20, 4);
Servo shutter;

String bluetoothLine, usbLine;
bool droppingBluetoothLine = false, droppingUsbLine = false;
bool rawState = HIGH, stableState = HIGH;  // HIGH = released, LOW = pressed
uint32_t changedAt = 0, lastDistanceAt = 0;

// ---------------------------------------------------------------------
// Send one line to the headset (Bluetooth) and to the USB Serial Monitor
// ---------------------------------------------------------------------
void sendLine(const String& msg) {
  Serial.println(msg);
#if !SIMULATION
  if (BTSerial.hasClient()) {
    BTSerial.print(msg);
    BTSerial.print('\n');
  }
#endif
}

// ---------------------------------------------------------------------
// LCD: write a full row (pads with spaces, cuts at 20 characters)
// ---------------------------------------------------------------------
void writeLcdLine(int row, String text) {
  if (text.length() > 20) text = text.substring(0, 20);
  while (text.length() < 20) text += ' ';
  lcd.setCursor(0, row);
  lcd.print(text);
}

// ---------------------------------------------------------------------
// Buzzer sounds (short and blocking, so commands stay simple)
// ---------------------------------------------------------------------
void playBeep() {
  tone(BUZZER_PIN, 1500, 80);
  delay(100);
  noTone(BUZZER_PIN);
}

void playWin() {
  const int notes[] = {523, 659, 784, 1047};  // C5 E5 G5 C6
  for (int i = 0; i < 4; i++) {
    tone(BUZZER_PIN, notes[i], 150);
    delay(180);
  }
  noTone(BUZZER_PIN);
}

void playAlarm() {
  for (int i = 0; i < 4; i++) {
    tone(BUZZER_PIN, 880, 150);
    delay(170);
    tone(BUZZER_PIN, 440, 150);
    delay(170);
  }
  noTone(BUZZER_PIN);
}

// ---------------------------------------------------------------------
// HC-SR04: one reading in cm, -1 if no echo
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

// Median of 5 readings removes isolated outliers (seen in class)
long readDistanceMedian() {
  long values[5];
  int count = 0;
  for (int i = 0; i < 5; i++) {
    long d = readDistanceOnce();
    if (d > 0) values[count++] = d;
    delay(5);
  }
  if (count == 0) return -1;
  // simple insertion sort
  for (int i = 1; i < count; i++) {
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
// Commands received from the headset (or typed in the Serial Monitor)
// ---------------------------------------------------------------------
void handleCommand(String command) {
  command.trim();
  if (command == "light:on") {
    digitalWrite(LED_PIN, HIGH);
  } else if (command == "light:off") {
    digitalWrite(LED_PIN, LOW);
  } else if (command == "shutter:close") {
    shutter.write(90);
  } else if (command == "shutter:open") {
    shutter.write(0);
  } else if (command == "buzz:beep") {
    playBeep();
  } else if (command == "buzz:win") {
    playWin();
  } else if (command == "buzz:alarm") {
    playAlarm();
  } else if (command.length() >= 5 && command.startsWith("lcd") && command.charAt(4) == ':') {
    // lcd1:<text> ... lcd4:<text>  -> row 1 to 4 of the LCD
    int row = command.charAt(3) - '1';
    if (row < 0 || row > 3) {
      Serial.print("Unknown command: ");
      Serial.println(command);
      return;
    }
    writeLcdLine(row, command.substring(5));
  } else {
    Serial.print("Unknown command: ");
    Serial.println(command);
    return;
  }
  Serial.print("Handled: ");
  Serial.println(command);
}

// Collect characters until '\n' (same approach as Lab A, 32 characters max)
void readCommands(Stream& input, String& line, bool& dropping) {
  int budget = 64;
  while (budget-- > 0 && input.available()) {
    char c = static_cast<char>(input.read());
    if (c == '\n') {
      if (!dropping && line.length()) handleCommand(line);
      line = "";
      dropping = false;
    } else if (c != '\r' && !dropping) {
      if (line.length() < 32) {
        line += c;
      } else {
        line = "";
        dropping = true;  // ignore an oversized command until its newline
      }
    }
  }
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);

#if SIMULATION
  pinMode(BUTTON_PIN, INPUT_PULLUP);  // plain push-button to GND in Wokwi
#else
  pinMode(BUTTON_PIN, INPUT);         // KS0029: HIGH released, LOW pressed
#endif
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  shutter.setPeriodHertz(50);
  shutter.attach(SERVO_PIN, 500, 2400);
  shutter.write(0);  // shutter open at start

  Wire.begin(SDA_PIN, SCL_PIN);
  lcd.init();
  lcd.backlight();
  writeLcdLine(0, "StormGuard");
  writeLcdLine(1, "Waiting for VR...");

  rawState = stableState = digitalRead(BUTTON_PIN);
  changedAt = millis();

#if !SIMULATION
  if (!BTSerial.begin(DEVICE_NAME)) {
    Serial.println("Bluetooth startup failed.");
    while (true) delay(1000);
  }
#endif
  Serial.print("Device ready: ");
  Serial.println(DEVICE_NAME);
}

void loop() {
  // 1) Commands from the headset and from the USB Serial Monitor
#if !SIMULATION
  readCommands(BTSerial, bluetoothLine, droppingBluetoothLine);
#endif
  readCommands(Serial, usbLine, droppingUsbLine);

  uint32_t now = millis();

  // 2) Doorbell button with debounce: send "bell" once per press
  bool reading = digitalRead(BUTTON_PIN);
  if (reading != rawState) {
    rawState = reading;
    changedAt = now;
  }
  if (now - changedAt >= DEBOUNCE_MS && stableState != rawState) {
    stableState = rawState;
    if (stableState == LOW) sendLine("bell");
  }

  // 3) Visitor distance, about 3 times per second
  if (now - lastDistanceAt >= DISTANCE_MS) {
    lastDistanceAt = now;
    long cm = readDistanceMedian();
    if (cm > 0) sendLine("dist:" + String(cm));
  }
}
