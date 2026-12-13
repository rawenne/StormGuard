# StormGuard: Secure Your Home

Cooperative **VR + IoT** game: a player in a **Meta Quest 3** headset has 2 minutes to secure a virtual house before a storm,
while a second player in the real world interacts with **connected hardware** driven by an ESP8266 / ESP32 board.
Every action in VR has an effect in the real world, and every real-world event shows up in VR.

![Wiring](docs/stormguard-wiring.png)

## How it works

| VR action / event | Real-world effect |
|---|---|
| Pull the shutter lever | SG90 servo turns 0° → 90° |
| Press the light switch | LED turns on |
| Visitor approaches the real door | HC-SR04 distance sent to VR, a visitor appears at the virtual door |
| Real doorbell button pressed | The bell rings in the virtual house |
| Timer, alerts, final score | Shown on a 20x4 I2C LCD |
| Win / lose | Melody or alarm on the buzzer |

The headset and the board exchange short text messages over **MQTT** (`home/bell`, `home/door/distance`, `home/shutter`, `home/light`, `home/buzzer`, `home/lcd/...`).

## Repository content

| Folder | Content |
|---|---|
| `firmware/esp8266_mqtt/` | Main firmware: NodeMCU ESP8266, Wi-Fi + MQTT, button debounce, median-filtered ultrasonic distance, servo, LCD, buzzer |
| `firmware/esp32_bluetooth_wokwi/` | ESP32 variant using Bluetooth Classic (SPP), with a **Wokwi** simulation (`diagram.json`) and a `SIMULATION` switch to test the commands in the Serial Monitor |
| `docs/` | Game Design Document (PDF) and wiring diagram |

Hardware: ESP8266 NodeMCU (or ESP32), KS0029 button, LED + 220/330 Ω, SG90 servo, HC-SR04 (with 1k/2k divider on Echo), LCD 2004 I2C, buzzer.

## Running the firmware

1. Arduino IDE 2 with the ESP8266 (or ESP32) core.
2. Libraries: *MQTT* by Joel Gaehwiler, *LiquidCrystal I2C* by Frank de Brabander (and *ESP32Servo* for the ESP32 version).
3. In `esp8266_mqtt.ino`, set `WIFI_SSID`, `WIFI_PASSWORD` and `MQTT_HOST` (a 2.4 GHz network and a Mosquitto broker).
4. Test without the headset with an MQTT client such as MQTTX, e.g. publish `CLOSE` on `home/shutter`.

The VR client (Unity 6.3, XR Interaction Toolkit, Meta Quest 3) is not included in this repository because it relies on third-party Asset Store content.

## Context

VR & IoT course project - 5th year, VR & Game Engineering, EPI Digital School (Sousse, Tunisia), 2026.

**Author:** Rawane Ben Ismail - [LinkedIn](https://www.linkedin.com/in/rawane-ben-ismail/)
