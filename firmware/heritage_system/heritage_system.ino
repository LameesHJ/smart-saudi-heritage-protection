// Smart Saudi Heritage Protection System - ESP32 firmware
// Hardware build with an optional SENSOR TEST MODE (see below).
#include <SPI.h>
#include <MFRC522.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <DHT.h>

// ====================================================================
// SENSOR TEST MODE
//   Line ACTIVE (no // in front)  -> the board runs the sensor test menu only.
//   Line COMMENTED (// in front)  -> the board runs the full project.
// After the tests pass, put // in front of the next line and upload again.
// ====================================================================
//#define SENSOR_TEST_MODE

// ---------- Pins ----------
#define PIN_DS18B20 4
#define PIN_DHT     16
#define PIN_PIR     21
#define PIN_VIB     2    // vibration DO. GPIO2 is a strapping pin: unplug this wire if upload fails
#define PIN_REED    15   // reed DO. GPIO15 is a strapping pin
#define PIN_BUZZER  17
#define PIN_RFID_SS 5
#define PIN_SCK     18
#define PIN_MOSI    23
#define PIN_MISO    19
#define PIN_RFID_RST 22

// ================= MODE =================
// 1 = Wokwi simulation (DHT22 part, passive buzzer, button/switch inputs)
// 0 = real hardware (DHT11, active buzzer via 2N2222, sensor modules)
#define SIM_MODE 0

#if SIM_MODE
  #define DHT_TYPE         DHT22   // Wokwi part is a DHT22 (DHT11 and DHT22 use different data formats)
  #define BUZZER_ACTIVE    0       // simulated buzzer driven with tone()
  #define SENSOR_PIN_MODE  INPUT_PULLUP
  #define VIB_ACTIVE_LEVEL LOW     // pushbutton to GND
  #define DOOR_OPEN_LEVEL  HIGH    // slide switch to GND = closed
#else
  #define DHT_TYPE         DHT11
  #define BUZZER_ACTIVE    1       // active buzzer: HIGH = sound, via 2N2222
  #define SENSOR_PIN_MODE  INPUT   // modules have their own comparator/pull-up on DO
  #define VIB_ACTIVE_LEVEL HIGH

  #define DOOR_OPEN_LEVEL  LOW     // CALIBRATE with test 5: level when the door is open (magnet away)
#endif

// ---------- Thresholds ----------
const float TEMP_MAX = 35.0;     // degC
const float HUM_MAX  = 70.0;     // %
const unsigned long AUTH_WINDOW_MS  = 10000;  // door may be opened after valid card
const unsigned long DENIED_ALARM_MS = 5000;

// ---------- Authorized cards ----------
// Run test 6 in SENSOR TEST MODE, scan your card, copy the printed UID line here.
const byte AUTH_UIDS[][4] = {
  { 0x00, 0x00, 0x00, 0x00 },   // card 1: replace with your card UID (see SENSOR TEST MODE, test 6)
  { 0x00, 0x00, 0x00, 0x00 }    // card 2
};

const int AUTH_COUNT = sizeof(AUTH_UIDS) / sizeof(AUTH_UIDS[0]);

MFRC522 rfid(PIN_RFID_SS, PIN_RFID_RST);
OneWire oneWire(PIN_DS18B20);
DallasTemperature ds18(&oneWire);
DHT dht(PIN_DHT, DHT_TYPE);

float tempC = NAN, humidity = NAN;
unsigned long lastDhtMs = 0, lastTempMs = 0, lastReportMs = 0;
unsigned long authUntil = 0, deniedUntil = 0;
bool alarmLatched = false;
String alarmReason = "NONE";
String lastAccess = "NONE";

// ====================================================================
// PERFORMANCE LOG (for the poster's "Performance measures")
//   1 = print [PERF] lines: firmware response time of every alarm, card counters.
//       Type 's' + Send in the Serial Monitor for a summary, 'r' to reset it.
//   0 = off.
// [PERF] lines do not start with "CSV,", so LabVIEW ignores them.
// ====================================================================
#define PERF_LOG 1

unsigned long alarmStartMs = 0;       // buzzer pattern starts from the alarm moment
#if PERF_LOG
unsigned long perfDetectUs = 0;       // when the triggering input was read
bool perfPending = false;
const char *perfReason = "";
unsigned long perfCount = 0, perfSumUs = 0, perfMaxUs = 0;
unsigned long cardsGranted = 0, cardsDenied = 0;
unsigned long loopReadUs = 0;
#endif

bool isAuthorized(const MFRC522::Uid &uid) {
  if (uid.size < 4) return false;
  for (int i = 0; i < AUTH_COUNT; i++) {
    bool match = true;
    for (int b = 0; b < 4; b++) if (uid.uidByte[b] != AUTH_UIDS[i][b]) match = false;
    if (match) return true;
  }
  return false;
}

void raiseAlarm(const char *reason, unsigned long detectUs) {
  if (!alarmLatched) {
    alarmLatched = true;
    alarmReason = reason;
    alarmStartMs = millis();
#if PERF_LOG
    perfDetectUs = detectUs;
    perfReason = reason;
    perfPending = true;
#endif
    Serial.printf("[ALARM] %s\n", reason);
  }
}

void handleRfid() {
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  Serial.print("[RFID] UID:");
  for (byte i = 0; i < rfid.uid.size; i++) Serial.printf(" %02X", rfid.uid.uidByte[i]);
  Serial.println();

  if (isAuthorized(rfid.uid)) {
    lastAccess = "AUTHORIZED";
#if PERF_LOG
    cardsGranted++;
    Serial.printf("[PERF] card GRANTED (granted=%lu denied=%lu)\n", cardsGranted, cardsDenied);
#endif
    authUntil = millis() + AUTH_WINDOW_MS;
    if (alarmLatched) Serial.println("[SYSTEM] Alarm cleared by authorized card");
    alarmLatched = false;
    alarmReason = "NONE";
    deniedUntil = 0;
    Serial.println("[RFID] Access GRANTED");
  } else {
    lastAccess = "UNAUTHORIZED";
#if PERF_LOG
    cardsDenied++;
    loopReadUs = micros();             // card decision moment = detection time for this alarm
    Serial.printf("[PERF] card DENIED (granted=%lu denied=%lu)\n", cardsGranted, cardsDenied);
#endif
    deniedUntil = millis() + DENIED_ALARM_MS;
    Serial.println("[RFID] Access DENIED");
  }
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

void updateBuzzer(bool on) {
  // 200 ms on / 200 ms off, counted from the alarm moment so the first beep starts at once
  bool beat = on && (((millis() - alarmStartMs) / 200) % 2 == 0);
#if BUZZER_ACTIVE
  digitalWrite(PIN_BUZZER, beat ? HIGH : LOW);
#else
  if (beat) tone(PIN_BUZZER, 2000); else noTone(PIN_BUZZER);
#endif
}

// ====================================================================
// SENSOR TEST SECTION (compiled only while SENSOR_TEST_MODE is defined)
// Serial Monitor: 115200 baud. Type a key in the input box and press Send.
// ====================================================================
#ifdef SENSOR_TEST_MODE

void buzzerWrite(bool on) {
#if BUZZER_ACTIVE
  digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
#else
  if (on) tone(PIN_BUZZER, 2000); else noTone(PIN_BUZZER);
#endif
}

void printMenu() {
  Serial.println();
  Serial.println("===== SENSOR TEST MENU (type a key, press Send) =====");
  Serial.println(" 1 = DS18B20 temperature");
  Serial.println(" 2 = DHT humidity");
  Serial.println(" 3 = PIR motion");
  Serial.println(" 4 = Vibration");
  Serial.println(" 5 = Reed (door)");
  Serial.println(" 6 = RFID RC522 (also prints your card UID)");
  Serial.println(" 7 = Buzzer");
  Serial.println(" a = all sensors live for 15 s");
  Serial.println(" m = show this menu");
  Serial.println("=====================================================");
}

// 1) DS18B20
void testTemp() {
  Serial.println("[TEST 1] DS18B20 (data on D4)");
  ds18.begin();
  int n = ds18.getDeviceCount();
  Serial.printf("  devices found on the bus: %d\n", n);
  if (n == 0) {
    Serial.println("  RESULT: NOT FOUND. Check: DQ -> D4, 4.7k between DQ and 3V3, VDD -> 3V3, GND -> GND,");
    Serial.println("          and that the flat side / leg order matches the datasheet.");
    return;
  }
  int good = 0;
  for (int i = 1; i <= 6; i++) {
    ds18.requestTemperatures();
    delay(800);
    float t = ds18.getTempCByIndex(0);
    Serial.printf("  reading %d: %.2f C", i, t);
    if (t == DEVICE_DISCONNECTED_C) Serial.println("   <- -127 means the sensor is not answering");
    else if (t == 85.0) Serial.println("   <- 85 is the power-on default, not a real reading");
    else { Serial.println(); good++; }
  }
  if (good >= 5) Serial.println("  RESULT: OK. Pinch the sensor and run again: the value should rise a few degrees.");
  else Serial.println("  RESULT: PROBLEM. Check the 4.7k pull-up, the power pins and the leg order.");
}

// 2) DHT
void testDht() {
  Serial.println("[TEST 2] DHT humidity sensor (data on D16)");
  if (millis() < 3000) delay(3000 - millis());
  int good = 0;
  for (int i = 1; i <= 5; i++) {
    float h = dht.readHumidity();
    float t = dht.readTemperature();
    if (isnan(h) || isnan(t)) {
      Serial.printf("  reading %d: FAILED (nan)\n", i);
    } else {
      Serial.printf("  reading %d: humidity %.1f %%   temperature %.1f C\n", i, h, t);
      good++;
    }
    delay(2200);
  }
  if (good >= 4) Serial.println("  RESULT: OK. Breathe near the sensor and run again: humidity should rise.");
  else Serial.println("  RESULT: PROBLEM. Check DATA -> D16, VCC -> 3V3, GND, and the pin labels. A bare 4-pin sensor needs a pull-up (4.7k or 10k) between DATA and VCC.");
}

// 3, 4, 5) digital sensors: watch a pin and report every change
void watchPin(const char *label, int pin, int activeLevel, const char *activeName,
              const char *idleName, unsigned long durationMs, const char *advice) {
  Serial.printf("[TEST] %s - watching for %lu s. Do the action now.\n", label, durationMs / 1000);
  int last = digitalRead(pin);
  Serial.printf("  start: raw=%d (%s)\n", last, last == activeLevel ? activeName : idleName);
  int changes = 0;
  unsigned long t0 = millis();
  while (millis() - t0 < durationMs) {
    int v = digitalRead(pin);
    if (v != last) {
      delay(20);                       // simple debounce
      v = digitalRead(pin);
      if (v != last) {
        last = v;
        changes++;
        Serial.printf("  +%lu ms: raw=%d -> %s\n", millis() - t0, v, v == activeLevel ? activeName : idleName);
      }
    }
    delay(5);
  }
  if (changes > 0) Serial.printf("  RESULT: OK, %d change(s) detected.\n", changes);
  else Serial.printf("  RESULT: NO CHANGE. %s\n", advice);
}

void testPir() {
  watchPin("3 PIR (OUT on D21)", PIN_PIR, HIGH, "MOTION", "no motion", 20000,
           "Wait about 60 s after power-up, wave a hand 20-30 cm in front, check VCC on the 5V rail and OUT on D21.");
}

void testVibration() {
  watchPin("4 Vibration (DO on D2)", PIN_VIB, VIB_ACTIVE_LEVEL, "VIBRATION", "calm", 15000,
           "Tap or shake the module, adjust its blue potentiometer, check VCC on 3V3 and DO on D2. "
           "The raw value you see during a tap tells you the right VIB_ACTIVE_LEVEL.");
}

void testReed() {
  watchPin("5 Reed (DO on D15)", PIN_REED, DOOR_OPEN_LEVEL, "DOOR OPEN", "door closed", 15000,
           "Bring the magnet close and then away, adjust the potentiometer, check VCC on 3V3 and DO on D15. "
           "The raw value when the magnet is away tells you the right DOOR_OPEN_LEVEL.");
}

// 6) RFID
void testRfid() {
  Serial.println("[TEST 6] RFID RC522");
  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.printf("  version register = 0x%02X\n", v);
  if (v == 0x00 || v == 0xFF) {
    Serial.println("  RESULT: READER NOT DETECTED. Check 3.3V (not 5V), GND, SDA->D5, SCK->D18,");
    Serial.println("          MOSI->D23, MISO->D19, RST->D22, and the soldering of the 8-pin header.");
    return;
  }
  Serial.println("  The reader answers over SPI. Hold a card or tag on it now (15 s).");
  int reads = 0;
  unsigned long t0 = millis();
  while (millis() - t0 < 15000) {
    if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
      reads++;
      Serial.print("  UID:");
      for (byte i = 0; i < rfid.uid.size; i++) Serial.printf(" %02X", rfid.uid.uidByte[i]);
      Serial.println();
      Serial.print("  paste into AUTH_UIDS: { ");
      for (byte i = 0; i < rfid.uid.size; i++) Serial.printf("0x%02X%s", rfid.uid.uidByte[i], i + 1 < rfid.uid.size ? ", " : "");
      Serial.println(" }");
      if (rfid.uid.size != 4) Serial.printf("  note: this UID has %d bytes; the project compares only the first 4.\n", rfid.uid.size);
      rfid.PICC_HaltA();
      rfid.PCD_StopCrypto1();
      Serial.println("  (remove the card and present it again to read it once more)");
    }
    delay(200);
  }
  if (reads > 0) Serial.printf("  RESULT: OK, %d card read(s).\n", reads);
  else Serial.println("  RESULT: reader answers but no card was read. Hold the card flat, within 3 cm of the coil side.");
}

// 7) Buzzer
void testBuzzer() {
  Serial.println("[TEST 7] Buzzer (D17 -> 1k -> 2N2222 base)");
  for (int i = 1; i <= 3; i++) {
    Serial.printf("  beep %d\n", i);
    buzzerWrite(true);
    delay(400);
    buzzerWrite(false);
    delay(400);
  }
  Serial.println("  Did you hear 3 beeps?");
  Serial.println("  Silent: check the 2N2222 leg order, the buzzer supply rail and voltage, and the 1k on the base.");
  Serial.println("  Always on or constant tone: transistor legs swapped, or the buzzer is passive (set BUZZER_ACTIVE to 0).");
}

// a) all sensors live
void testAllLive() {
  Serial.println("[TEST a] all sensors live for 15 s. Trigger things now!");
  Serial.println("  temp_c | hum_pct | motion | vibration | door   | card");
  for (int s = 0; s < 15; s++) {
    ds18.requestTemperatures();
    bool pirHit = false, vibHit = false, doorOpen = false;
    String uid = "-";
    unsigned long t0 = millis();
    while (millis() - t0 < 1000) {
      if (digitalRead(PIN_PIR) == HIGH) pirHit = true;
      if (digitalRead(PIN_VIB) == VIB_ACTIVE_LEVEL) vibHit = true;
      if (digitalRead(PIN_REED) == DOOR_OPEN_LEVEL) doorOpen = true;
      if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
        uid = "";
        for (byte i = 0; i < rfid.uid.size; i++) {
          char b[4];
          snprintf(b, sizeof(b), "%02X", rfid.uid.uidByte[i]);
          uid += b;
        }
        rfid.PICC_HaltA();
        rfid.PCD_StopCrypto1();
      }
      delay(5);
    }
    float t = ds18.getTempCByIndex(0);
    if (s % 2 == 0) humidity = dht.readHumidity();
    char tb[12], hb[12];
    if (t == DEVICE_DISCONNECTED_C) snprintf(tb, sizeof(tb), "--"); else snprintf(tb, sizeof(tb), "%.1f", t);
    if (isnan(humidity)) snprintf(hb, sizeof(hb), "--"); else snprintf(hb, sizeof(hb), "%.1f", humidity);
    Serial.printf("  %-6s | %-7s | %-6s | %-9s | %-6s | %s\n", tb, hb,
                  pirHit ? "YES" : "no", vibHit ? "YES" : "no", doorOpen ? "OPEN" : "closed", uid.c_str());
  }
  Serial.println("  done. (motion / vibration / door show YES or OPEN if it happened at any time during that second)");
}

void testLoop() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c == '\n' || c == '\r' || c == ' ') return;
  switch (c) {
    case '1': testTemp(); break;
    case '2': testDht(); break;
    case '3': testPir(); break;
    case '4': testVibration(); break;
    case '5': testReed(); break;
    case '6': testRfid(); break;
    case '7': testBuzzer(); break;
    case 'a': case 'A': testAllLive(); break;
    default: break;
  }
  while (Serial.available()) Serial.read();   // drop keys typed during a test
  printMenu();
}

#endif  // SENSOR_TEST_MODE

// ====================================================================
// SETUP
// ====================================================================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_VIB, INPUT_PULLDOWN);
  pinMode(PIN_REED, SENSOR_PIN_MODE);
  pinMode(PIN_BUZZER, OUTPUT);

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_RFID_SS);
  rfid.PCD_Init();
  ds18.begin();
  ds18.setWaitForConversion(false);
  ds18.requestTemperatures();
  dht.begin();

#ifdef SENSOR_TEST_MODE
  delay(500);
  Serial.println("Smart Saudi Heritage Protection System - SENSOR TEST MODE");
  Serial.printf("[CAL] raw reed=%d  raw vibration=%d  (door closed, no vibration)\n",
                digitalRead(PIN_REED), digitalRead(PIN_VIB));
  printMenu();
#else
  Serial.println("Smart Saudi Heritage Protection System - READY");
#if !SIM_MODE
  // Calibration aid: raw levels at rest (door closed, no vibration)
  Serial.printf("[CAL] raw door=%d  raw vibration=%d\n", digitalRead(PIN_REED), digitalRead(PIN_VIB));
#endif
  Serial.println("CSV,temp_c,hum_pct,motion,vibration,door,access,alarm,reason");
#endif
}

#if PERF_LOG
// 's' = print summary, 'r' = reset counters (type in Serial Monitor, press Send)
void perfSerialCommands() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c == 's' || c == 'S') {
    Serial.println("[PERF] ===== SUMMARY =====");
    Serial.printf("[PERF] alarms measured: %lu\n", perfCount);
    if (perfCount) Serial.printf("[PERF] firmware response: avg %.3f ms, max %.3f ms\n",
                                 perfSumUs / 1000.0 / perfCount, perfMaxUs / 1000.0);
    Serial.printf("[PERF] cards granted: %lu, denied: %lu\n", cardsGranted, cardsDenied);
    Serial.println("[PERF] (card accuracy = correct decisions / attempts, counted by you)");
  } else if (c == 'r' || c == 'R') {
    perfCount = perfSumUs = perfMaxUs = 0;
    cardsGranted = cardsDenied = 0;
    Serial.println("[PERF] counters reset");
  }
}
#endif

// ====================================================================
// FULL PROJECT LOOP
// ====================================================================
void projectLoop() {
  unsigned long now = millis();

  // Temperature (DS18B20) - async read every 1 s
  if (now - lastTempMs >= 1000) {
    float t = ds18.getTempCByIndex(0);
    if (t != DEVICE_DISCONNECTED_C) tempC = t;
    ds18.requestTemperatures();
    lastTempMs = now;
  }
  // Humidity (DHT) - min 2 s between reads
  if (now - lastDhtMs >= 2000) {
    float h = dht.readHumidity();
    if (!isnan(h)) humidity = h;
    lastDhtMs = now;
  }

#if PERF_LOG
  loopReadUs = micros();               // inputs are read now
  perfSerialCommands();
#endif
  bool motion    = digitalRead(PIN_PIR) == HIGH;
  bool vibration = digitalRead(PIN_VIB) == VIB_ACTIVE_LEVEL;
  bool doorOpen  = digitalRead(PIN_REED) == DOOR_OPEN_LEVEL;
  bool authActive = now < authUntil;

  handleRfid();

  // Alarm rules
#if PERF_LOG
  unsigned long tUs = loopReadUs;      // updated by handleRfid() if a card was denied
#else
  unsigned long tUs = 0;
#endif
  if (doorOpen && !authActive)  raiseAlarm("DOOR_OPENED_WITHOUT_AUTH", tUs);
  if (vibration && !authActive) raiseAlarm("TAMPERING_VIBRATION", tUs);
  if (now < deniedUntil)        raiseAlarm("UNAUTHORIZED_CARD", tUs);

  bool envWarning = (!isnan(tempC) && tempC > TEMP_MAX) || (!isnan(humidity) && humidity > HUM_MAX);
  updateBuzzer(alarmLatched);
#if PERF_LOG
  if (perfPending) {                   // buzzer output has just been switched on
    unsigned long dt = micros() - perfDetectUs;
    perfPending = false;
    perfCount++; perfSumUs += dt; if (dt > perfMaxUs) perfMaxUs = dt;
    Serial.printf("[PERF] %s firmware response = %lu us (%.3f ms)\n", perfReason, dt, dt / 1000.0);
  }
#endif

  // Telemetry for LabVIEW (1 line / second, CSV)
  if (now - lastReportMs >= 1000) {
    lastReportMs = now;
    Serial.printf("CSV,%.1f,%.1f,%d,%d,%s,%s,%d,%s%s\n",
                  tempC, humidity, motion, vibration,
                  doorOpen ? "OPEN" : "CLOSED", lastAccess.c_str(),
                  alarmLatched, alarmReason.c_str(),
                  envWarning ? " ENV_WARNING" : "");
  }
}

void loop() {
#ifdef SENSOR_TEST_MODE
  testLoop();
#else
  projectLoop();
#endif
}
