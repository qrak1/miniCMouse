#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <Preferences.h>

#define LED_PIN 8  // Super Mini: dioda na GPIO8, świeci stanem niskim

// ---------- BLE HID mysz (własna implementacja) ----------
static const uint8_t reportMap[] = {
  0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x01,
  0x09, 0x01, 0xA1, 0x00,
  0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
  0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
  0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
  0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38,
  0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
  0xC0, 0xC0
};

NimBLEHIDDevice* hid = nullptr;
NimBLECharacteristic* inputReport = nullptr;
volatile bool bleConnected = false;

class ServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    bleConnected = true;
  }
  void onDisconnect(NimBLEServer* s, NimBLEConnInfo& info, int reason) override {
    bleConnected = false;
    NimBLEDevice::startAdvertising();
  }
};

void sendMouse(uint8_t buttons, int8_t x, int8_t y, int8_t wheel) {
  if (!bleConnected || !inputReport) return;
  uint8_t report[4] = { buttons, (uint8_t)x, (uint8_t)y, (uint8_t)wheel };
  inputReport->setValue(report, sizeof(report));
  inputReport->notify();
}

void mouseMove(int8_t x, int8_t y) { sendMouse(0, x, y, 0); }

void mouseClickLeft() {
  sendMouse(1, 0, 0, 0);
  delay(50);
  sendMouse(0, 0, 0, 0);
}

void bleSetup() {
  NimBLEDevice::init("ESP32 Mouse");
  NimBLEDevice::setSecurityAuth(true, false, true);

  NimBLEServer* server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCB());

  hid = new NimBLEHIDDevice(server);
  inputReport = hid->getInputReport(1);
  hid->setManufacturer("DIY");
  hid->setPnp(0x02, 0xe502, 0xa111, 0x0210);
  hid->setHidInfo(0x00, 0x01);
  hid->setReportMap((uint8_t*)reportMap, sizeof(reportMap));
  hid->startServices();
  hid->setBatteryLevel(100);

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setAppearance(0x03C2);  // mysz
  adv->addServiceUUID(hid->getHidService()->getUUID());
  adv->start();
}

// ---------- Ustawienia i logika ----------
Preferences prefs;

uint32_t intervalSec = 60;
bool enabled = true;
bool clickEnabled = false;
bool randomEnabled = false;

unsigned long lastMove = 0;
unsigned long nextDelayMs = 30000;
bool dir = false;
String inputLine = "";

void scheduleNext() {
  unsigned long base = intervalSec * 1000UL;
  if (randomEnabled) {
    nextDelayMs = random(base * 7 / 10, base * 13 / 10 + 1);
  } else {
    nextDelayMs = base;
  }
}

void blink() {
  digitalWrite(LED_PIN, LOW);
  delay(80);
  digitalWrite(LED_PIN, HIGH);
}

void doMove() {
  int8_t d = dir ? 5 : -5;
  mouseMove(d, 0);
  delay(50);
  mouseMove(-d, 0);
  if (clickEnabled) {
    delay(50);
    mouseClickLeft();
  }
  dir = !dir;
  blink();
}

void printStatus() {
  Serial.printf("Interwal: %u s | aktywne: %s | klikanie: %s | losowy: %s | BLE: %s\n",
                (unsigned)intervalSec,
                enabled ? "tak" : "nie",
                clickEnabled ? "tak" : "nie",
                randomEnabled ? "tak" : "nie",
                bleConnected ? "polaczono" : "brak");
}

void handleCommand(String line) {
  line.trim();
  line.toLowerCase();
  if (line.length() == 0) return;

  if (line.startsWith("interval ")) {
    int v = line.substring(9).toInt();
    if (v >= 1 && v <= 3600) {
      intervalSec = v;
      prefs.putUInt("interval", intervalSec);
      scheduleNext();
      Serial.printf("OK, interwal: %u s\n", (unsigned)intervalSec);
    } else {
      Serial.println("Zakres: 1-3600 s");
    }
  } else if (line == "on") {
    enabled = true;
    prefs.putBool("enabled", true);
    Serial.println("OK, wlaczone");
  } else if (line == "off") {
    enabled = false;
    prefs.putBool("enabled", false);
    Serial.println("OK, wylaczone");
  } else if (line == "click on") {
    clickEnabled = true;
    prefs.putBool("click", true);
    Serial.println("OK, klikanie wlaczone");
  } else if (line == "click off") {
    clickEnabled = false;
    prefs.putBool("click", false);
    Serial.println("OK, klikanie wylaczone");
  } else if (line == "random on") {
    randomEnabled = true;
    prefs.putBool("random", true);
    scheduleNext();
    Serial.println("OK, losowy interwal wlaczony");
  } else if (line == "random off") {
    randomEnabled = false;
    prefs.putBool("random", false);
    scheduleNext();
    Serial.println("OK, losowy interwal wylaczony");
  } else if (line == "test") {
    if (bleConnected) {
      doMove();
      Serial.println("OK, ruch testowy");
    } else {
      Serial.println("Brak polaczenia BLE");
    }
  } else if (line == "status") {
    printStatus();
  } else {
    Serial.println("Polecenia: interval <s>, on, off, click on/off, random on/off, test, status");
  }
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (inputLine.length() > 0) {
        handleCommand(inputLine);
        inputLine = "";
      }
    } else if (inputLine.length() < 64) {
      inputLine += c;
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);

  prefs.begin("mouse", false);
  intervalSec   = prefs.getUInt("interval", 30);
  enabled       = prefs.getBool("enabled", true);
  clickEnabled  = prefs.getBool("click", false);
  randomEnabled = prefs.getBool("random", false);

  randomSeed(esp_random());
  scheduleNext();

  bleSetup();
  Serial.println("Start. Wpisz 'status' lub 'test'.");
}

void loop() {
  readSerial();

  if (enabled && bleConnected && millis() - lastMove >= nextDelayMs) {
    lastMove = millis();
    doMove();
    scheduleNext();
  }

  delay(20);
}