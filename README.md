# Anti-Drowsiness Detection System

A real-time drowsiness detection system embedded in smart glasses using **ESP32**, **IR sensor**, and **MPU6050**, with live monitoring via **Blynk IoT** and a **Wi-Fi HTML dashboard**.

---

## Hardware Used

| Component | Purpose |
|---|---|
| ESP32 | Main microcontroller + Wi-Fi |
| IR Sensor | Eyelid blink detection |
| MPU6050 | Head tilt / movement tracking |
| Buzzer / LED | Alert output |
| Smart Glasses Frame | Wearable housing |

---

## Features

- Real-time eyelid monitoring using IR sensor embedded in glasses frame
- Head movement detection via MPU6050 gyroscope + accelerometer
- Sensor fusion — combines blink frequency + head tilt for reliable detection
- Blynk IoT dashboard for wireless mobile monitoring
- HTML web dashboard served directly from ESP32 over Wi-Fi — no internet needed
- Instant alert (buzzer/LED) triggered on drowsiness detection

---

## How It Works

1. IR sensor detects eyelid closure duration
2. MPU6050 tracks head drop / nodding
3. ESP32 fuses both signals — if drowsiness threshold exceeded, alert fires
4. Live data streamed to Blynk and HTML dashboard simultaneously

---

## Setup

**Requirements**
- Arduino IDE with ESP32 board package
- Libraries: `WiFi.h`, `WebServer.h`, `MPU6050`, `BlynkSimpleEsp32`

**Steps**
1. Clone this repo
2. Open `Anti_Drowsiness_Monitor_Completed.ino` in Arduino IDE
3. Update Wi-Fi credentials and Blynk Auth Token in the code
4. Flash to ESP32
5. Connect to the ESP32's Wi-Fi AP and open dashboard in browser at `192.168.4.1`

---

## Dashboard

The ESP32 hosts a live HTML dashboard accessible at `192.168.4.1` after connecting to its Wi-Fi access point. Displays:
- Eyelid status
- Head tilt angle
- Alert history

---

## Author

**Harie Goutaym D A** — B.Tech ELC (IoT), Amrita Vishwa Vidyapeetham

[LinkedIn](https://linkedin.com/in/harie-goutaym-d-a-67722a36a)
