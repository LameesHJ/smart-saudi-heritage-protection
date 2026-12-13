# Smart Saudi Heritage Protection System 🏛️

An ESP32-based monitoring and security unit for museum display cases, with a live LabVIEW dashboard.

Museum artifacts can be damaged by heat, humidity, physical contact or unauthorized access. This system watches the environment around a display case, detects tampering and unauthorized opening, lets staff open the case with an RFID card, and sounds a local alarm when something is wrong. All readings are sent to a LabVIEW dashboard that displays them live and saves them to a CSV file.

![Project](images/project.jpg)

## Features

- **Environment monitoring:** temperature (DS18B20) and humidity (DHT11), with a warning above **35 °C** or **70 % RH**
- **Motion detection:** PIR sensor near the case (shown on the dashboard, no buzzer)
- **Tamper detection:** vibration sensor on the case
- **Door monitoring:** reed switch and magnet on the case door
- **Staff access:** RC522 RFID reader; an authorized card clears the alarm and opens a 10-second access window
- **Local alarm:** active buzzer, 200 ms on / 200 ms off
- **LabVIEW dashboard:** live gauges, LEDs, status text, a live chart, and CSV data logging

## Alarm logic

The ESP32 makes every alarm decision. LabVIEW is used for monitoring only.

| Event | Result |
|---|---|
| Door opened without a valid card | Alarm `DOOR_OPENED_WITHOUT_AUTH` |
| Vibration without a valid card | Alarm `TAMPERING_VIBRATION` |
| Unknown RFID card | Alarm `UNAUTHORIZED_CARD` |
| Temperature > 35 °C or humidity > 70 % | `ENV_WARNING` on the dashboard (no buzzer) |
| Motion | Shown on the dashboard (no buzzer) |

An alarm stays on (latched) until an authorized card is scanned.

## Hardware

| Component | ESP32 pin | Notes |
|---|---|---|
| ESP32 DevKit (30-pin) | | Main controller |
| DS18B20 temperature | D4 | 4.7 kΩ pull-up between DQ and 3.3 V |
| DHT11 humidity | D16 | 3.3 V |
| PIR HC-SR501 | D21 | Powered from VIN (5 V) |
| Vibration module (SW-420) | D2 | 3.3 V |
| Reed switch module | D15 | 3.3 V |
| Active buzzer | D17 | Through a 2N2222 transistor, 1 kΩ on the base |
| RC522 RFID | SS D5, SCK D18, MOSI D23, MISO D19, RST D22 | **3.3 V only** |

All grounds are common. Total component cost: about **259 SAR**.

> **Note:** D2 and D15 are ESP32 strapping pins. If uploading fails with a boot-mode error, unplug these two wires during upload.

## Software

### Firmware (`firmware/heritage_system/heritage_system.ino`)

1. Install the **Arduino IDE** and the **esp32** board package (tested with version 2.0.17).
2. Install these libraries from the Library Manager:
   - MFRC522
   - OneWire
   - DallasTemperature
   - DHT sensor library (with Adafruit Unified Sensor)
3. Open the sketch, select **ESP32 Dev Module** and the right COM port, and upload.

Settings at the top of the sketch:

| Setting | Purpose |
|---|---|
| `SENSOR_TEST_MODE` | Remove the `//` to run a menu that tests each sensor on its own (Serial Monitor, 115200 baud) |
| `SIM_MODE` | `1` for Wokwi simulation, `0` for real hardware |
| `AUTH_UIDS` | Authorized card UIDs. Run test 6 in sensor test mode, scan your card, and paste the printed UID here |
| `TEMP_MAX`, `HUM_MAX` | Warning thresholds (35 °C, 70 %) |

### Serial output

Every second the ESP32 sends one CSV line at **115200 baud**:

```
CSV,temp_c,hum_pct,motion,vibration,door,access,alarm,reason
CSV,26.3,45.0,0,0,CLOSED,NONE,0,NONE
```

Event lines such as `[ALARM]` and `[RFID]` are also printed. LabVIEW ignores them.

### LabVIEW (`labview/Heritage_Protection_SERIAL.vi`)

Built with **LabVIEW 2026 Q3**.

1. Close the Arduino Serial Monitor (only one program can use the COM port).
2. Open the VI, choose the COM port in **VISA resource name**, and press **Run**.
3. Readings are saved to `heritage_log.csv`. Change the file path constant in the block diagram to match your computer.

**How the block diagram works:**
- *VISA Configure Serial Port* opens the port at 115200 baud.
- In the main loop, *VISA Read* reads each line and *Scan From String* splits it into eight values.
- The values drive the gauges, LEDs, status text and the live chart.
- *Build Array* and *Write Delimited Spreadsheet* append time, humidity and temperature to the CSV log.

![Front panel](images/front_panel.png)

![Block diagram](images/block_diagram.png)

## Testing

All alarm scenarios were first tested in a **Wokwi** simulation, then every sensor and alarm was tested on the real hardware.

## Documentation

- [Presentation](docs/Presentation.pdf)

## Future improvements

- Use the ESP32's built-in Wi-Fi to send alerts to a phone or a cloud dashboard
- Add a camera module to capture an image when an alarm is triggered
- Add a backup battery

## Team

- **Lamees Alrefaei**
- **Shahad Alshahwan**

Supervised by **Ms. Atiya Azmi**
Department of Computer Science & Engineering, Yanbu Industrial College (YIC), 2026
