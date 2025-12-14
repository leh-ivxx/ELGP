#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <Preferences.h>
#include <BluetoothSerial.h>

// =======================================================
//              SMOOTH CENTER ANALOG SCALING
// =======================================================
int8_t smoothAxis(int raw, bool invert) {

  raw = constrain(raw, 24, 3180);

  // Normalize → -1.0 .. +1.0
  float x = (raw / 3180.0f) * 2.0f - 1.0f;

  // Deadzone
  const float dead = 0.06f;
  if (fabs(x) < dead) x = 0;

  // Remove deadzone gap
  if (x > 0) x = (x - dead) / (1.0f - dead);
  if (x < 0) x = (x + dead) / (1.0f - dead);

  // Curve (quadratic)
  float curved = (x >= 0) ? (x * x) : -(x * x);

  int out = (int)(curved * 127.0f);
  if (invert) out = -out;

  return (int8_t)constrain(out, -127, 127);
}

// ====== Pin definitions ======
struct PinDef {
  int gpio;
  const char* name;
  bool isAnalog;
};
PinDef pins[] = {
  { 23, "GPIO23", false },
  { 21, "GPIO21", false },
  { 19, "GPIO19", false },
  { 18, "GPIO18", false },
  { 17, "GPIO17", false },
  { 16, "GPIO16", false },
  { 33, "GPIO33", false },  
  { 32, "GPIO32", false },
  { 35, "ADC35", true },
  { 34, "ADC34", true },
  { 39, "ADC39", true },
  { 36, "ADC36", true }
};
const int PIN_COUNT = sizeof(pins) / sizeof(pins[0]);

// ====== Mapping ======
struct MappingItem {
  uint8_t type;  // 0=none,1=button,2=axis
  uint8_t id;
  bool invert;
  uint8_t rgb;  // 0=none,1=red,2=green,3=blue
} mapping[PIN_COUNT];

// ====== State ======
Preferences prefs;
BluetoothSerial SerialBT;

// Receiver peer MAC
uint8_t peerMac[] = { 0xCC, 0x8D, 0xA2, 0xEC, 0xDC, 0xAC };

// ====== ESP-NOW Message ======
typedef struct {
  uint32_t t;
  int8_t axes[6];
  uint32_t buttons;
  uint8_t rgb;
} GamepadPacket;

GamepadPacket packet;

// =======================================================
//                 MAPPING LOAD / SAVE
// =======================================================

void loadMapping() {
  for (int i = 0; i < PIN_COUNT; i++) {
    mapping[i].type = 0;
    mapping[i].id = 0;
    mapping[i].invert = false;
    mapping[i].rgb = 0;
  }
  prefs.begin("pinmap", true);
  String csv = prefs.getString("map", "");
  prefs.end();
  if (csv.length() == 0) return;

  int pin = 0;
  int idx = 0;
  while (idx < csv.length() && pin < PIN_COUNT) {
    int sep = csv.indexOf(';', idx);
    String token = (sep == -1) ? csv.substring(idx) : csv.substring(idx, sep);
    idx = (sep == -1) ? csv.length() : sep + 1;

    int a = token.indexOf(',');
    int b = token.indexOf(',', a + 1);
    int c = token.indexOf(',', b + 1);
    if (a < 0 || b < 0 || c < 0) {
      pin++;
      continue;
    }

    mapping[pin].type = token.substring(0, a).toInt();
    mapping[pin].id = token.substring(a + 1, b).toInt();
    mapping[pin].invert = (token.substring(b + 1, c).toInt() != 0);
    mapping[pin].rgb = token.substring(c + 1).toInt();
    pin++;
  }
}

void saveMapping(const String& body) {
  prefs.begin("pinmap", false);
  prefs.putString("map", body);
  prefs.end();
}

void sendMappingBT() {
  String out;
  for (int i = 0; i < PIN_COUNT; i++) {
    if (i) out += ';';
    out += String(mapping[i].type) + "," + String(mapping[i].id) + "," +
           (mapping[i].invert ? "1" : "0") + "," + String(mapping[i].rgb);
  }
  SerialBT.println(out);
}

void handleBluetoothCommand(const String& cmd) {
  if (cmd == "GET_MAP") {
    sendMappingBT();
    return;
  }

  String csv = cmd;
  int pos = 0;
  int pin = 0;
  bool ok = true;

  while (pos < csv.length() && pin < PIN_COUNT) {
    int sep = csv.indexOf(';', pos);
    String token = (sep == -1) ? csv.substring(pos) : csv.substring(pos, sep);
    pos = (sep == -1) ? csv.length() : sep + 1;

    int a = token.indexOf(',');
    int b = token.indexOf(',', a + 1);
    int c = token.indexOf(',', b + 1);
    if (a < 0 || b < 0 || c < 0) {
      ok = false;
      break;
    }

    mapping[pin].type = token.substring(0, a).toInt();
    mapping[pin].id = token.substring(a + 1, b).toInt();
    mapping[pin].invert = (token.substring(b + 1, c).toInt() != 0);
    mapping[pin].rgb = token.substring(c + 1).toInt();
    pin++;
  }

  if (ok) {
    prefs.begin("pinmap", false);
    prefs.putString("map", csv);
    prefs.end();
    SerialBT.println("OK");
  } else {
    SerialBT.println("ERR");
  }
}

// =======================================================
// FIXED ANALOG SCALING IMPLEMENTED HERE
// =======================================================

void sendGamepad() {
  memset(&packet, 0, sizeof(packet));
  packet.t = millis();

  int8_t axes[6] = {0};
  uint32_t buttons = 0;
  uint8_t rgb_mask = 0;

  for (int i = 0; i < PIN_COUNT; i++) {
    auto &m = mapping[i];
    if (m.type == 0) continue;

    // ===== ANALOG PIN =====
    if (pins[i].isAnalog) {
      int raw = analogRead(pins[i].gpio);
      raw = constrain(raw, 24, 3180);

      // ---- NEW SMOOTH SCALING ----
      if (m.type == 2) {
        int8_t out = smoothAxis(raw, m.invert);
        if (m.id < 6) axes[m.id] = out;
        if (m.rgb && abs(out) > 64) rgb_mask |= (1 << (m.rgb - 1));
      }

      if (m.type == 1) {
        bool pressed = (raw > 2048);
        if (m.invert) pressed = !pressed;
        if (pressed) buttons |= (1UL << m.id);
        if (pressed && m.rgb) rgb_mask |= (1 << (m.rgb - 1));
      }
    }

    // ===== DIGITAL PIN =====
    else {
      bool pressed = (digitalRead(pins[i].gpio) == LOW);
      if (m.invert) pressed = !pressed;

      if (m.type == 1) {
        if (pressed) buttons |= (1UL << m.id);
        if (pressed && m.rgb) rgb_mask |= (1 << (m.rgb - 1));
      }

      if (m.type == 2) {
        int8_t out = pressed ? -127 : 127;
        if (m.id < 6) axes[m.id] = out;
        if (pressed && m.rgb) rgb_mask |= (1 << (m.rgb - 1));
      }
    }
  }

  memcpy(packet.axes, axes, sizeof(axes));
  packet.buttons = buttons;
  packet.rgb = rgb_mask;

  esp_now_send(peerMac, (uint8_t*)&packet, sizeof(packet));
}

// =======================================================
//            ESP-NOW + Bluetooth Setup
// =======================================================

void setupESPNow() {
  WiFi.mode(WIFI_STA);
  if (esp_now_init() != ESP_OK) return;

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, peerMac, 6);
  peerInfo.encrypt = false;
  esp_now_add_peer(&peerInfo);
}

void setupBluetooth() {
  SerialBT.begin("GP3RS");
}

// =======================================================
//                     MAIN SETUP/LOOP
// =======================================================

void setup() {
  Serial.begin(115200);
  delay(800);

  loadMapping();

  for (int i = 0; i < PIN_COUNT; i++)
    if (!pins[i].isAnalog)
      pinMode(pins[i].gpio, INPUT_PULLUP);

  setupESPNow();
  setupBluetooth();
}

unsigned long lastSend = 0;

void loop() {
  if (SerialBT.available()) {
    String cmd = SerialBT.readStringUntil('\n');
  cmd.trim(); if (cmd.length()) handleBluetoothCommand(cmd);  }

  if (millis() - lastSend > 25) {
    lastSend = millis();
    sendGamepad();
  }
}


/*#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <Preferences.h>
#include <BluetoothSerial.h>

// ====== Pin definitions ======
struct PinDef {
  int gpio;
  const char* name;
  bool isAnalog;
};
PinDef pins[] = {
  { 23, "GPIO23", false },
  { 21, "GPIO21", false },
  { 19, "GPIO19", false },
  { 18, "GPIO18", false },
  { 17, "GPIO17", false },
  { 16, "GPIO16", false },
  { 33, "GPIO33", false },  
  { 32, "GPIO32", false },
  { 35, "ADC35", true },
  { 34, "ADC34", true },
  { 39, "ADC39", true },
  { 36, "ADC36", true }
};
const int PIN_COUNT = sizeof(pins) / sizeof(pins[0]);

// ====== Mapping ======
struct MappingItem {
  uint8_t type;  // 0=none,1=button,2=axis
  uint8_t id;
  bool invert;
  uint8_t rgb;  // 0=none,1=red,2=green,3=blue
} mapping[PIN_COUNT];

// ====== State ======
Preferences prefs;
BluetoothSerial SerialBT;

// Receiver peer MAC
uint8_t peerMac[] = { 0xCC, 0x8D, 0xA2, 0xEC, 0xDC, 0xAC };

// ====== ESP-NOW Message ======
typedef struct {
  uint32_t t;
  int8_t axes[6];
  uint32_t buttons;
  uint8_t rgb;
} GamepadPacket;

GamepadPacket packet;

// =======================================================
//                 MAPPING LOAD / SAVE
// =======================================================

void loadMapping() {
  for (int i = 0; i < PIN_COUNT; i++) {
    mapping[i].type = 0;
    mapping[i].id = 0;
    mapping[i].invert = false;
    mapping[i].rgb = 0;
  }
  prefs.begin("pinmap", true);
  String csv = prefs.getString("map", "");
  prefs.end();
  if (csv.length() == 0) return;

  int pin = 0;
  int idx = 0;
  while (idx < csv.length() && pin < PIN_COUNT) {
    int sep = csv.indexOf(';', idx);
    String token = (sep == -1) ? csv.substring(idx) : csv.substring(idx, sep);
    idx = (sep == -1) ? csv.length() : sep + 1;

    int a = token.indexOf(',');
    int b = token.indexOf(',', a + 1);
    int c = token.indexOf(',', b + 1);
    if (a < 0 || b < 0 || c < 0) {
      pin++;
      continue;
    }

    mapping[pin].type = token.substring(0, a).toInt();
    mapping[pin].id = token.substring(a + 1, b).toInt();
    mapping[pin].invert = (token.substring(b + 1, c).toInt() != 0);
    mapping[pin].rgb = token.substring(c + 1).toInt();
    pin++;
  }
}

void saveMapping(const String& body) {
  prefs.begin("pinmap", false);
  prefs.putString("map", body);
  prefs.end();
}

void sendMappingBT() {
  String out;
  for (int i = 0; i < PIN_COUNT; i++) {
    if (i) out += ';';
    out += String(mapping[i].type) + "," + String(mapping[i].id) + "," +
           (mapping[i].invert ? "1" : "0") + "," + String(mapping[i].rgb);
  }
  SerialBT.println(out);
}

void handleBluetoothCommand(const String& cmd) {
  if (cmd == "GET_MAP") {
    sendMappingBT();
    return;
  }

  String csv = cmd;
  int pos = 0;
  int pin = 0;
  bool ok = true;

  while (pos < csv.length() && pin < PIN_COUNT) {
    int sep = csv.indexOf(';', pos);
    String token = (sep == -1) ? csv.substring(pos) : csv.substring(pos, sep);
    pos = (sep == -1) ? csv.length() : sep + 1;

    int a = token.indexOf(',');
    int b = token.indexOf(',', a + 1);
    int c = token.indexOf(',', b + 1);
    if (a < 0 || b < 0 || c < 0) {
      ok = false;
      break;
    }

    mapping[pin].type = token.substring(0, a).toInt();
    mapping[pin].id = token.substring(a + 1, b).toInt();
    mapping[pin].invert = (token.substring(b + 1, c).toInt() != 0);
    mapping[pin].rgb = token.substring(c + 1).toInt();
    pin++;
  }

  if (ok) {
    prefs.begin("pinmap", false);
    prefs.putString("map", csv);
    prefs.end();
    SerialBT.println("OK");
  } else {
    SerialBT.println("ERR");
  }
}

// =======================================================
//                GAMEPAD SENDER FIXED
// =======================================================

void sendGamepad() {
  memset(&packet, 0, sizeof(packet));
  packet.t = millis();

  int8_t axes[6] = {0};
  uint32_t buttons = 0;
  uint8_t rgb_mask = 0;

  for (int i = 0; i < PIN_COUNT; i++) {
    auto &m = mapping[i];
    if (m.type == 0) continue;

    // ===== ANALOG PIN =====
    if (pins[i].isAnalog) {
      int raw = analogRead(pins[i].gpio);
      raw=constrain(raw, 0, 3180);
Serial.println(raw);
      if (m.type == 2) { // axis
        int val = map(raw, 0, 3180, -127, 127);
        int8_t out = m.invert ? -val : val;
        if (m.id < 6) axes[m.id] = out;

        if (m.rgb && abs(out) > 64) rgb_mask |= (1 << (m.rgb - 1));
      }

      if (m.type == 1) { // analog as button
        bool pressed = (raw > 2048);
        if (m.invert) pressed = !pressed;

        if (pressed) buttons |= (1UL << m.id);
        if (pressed && m.rgb) rgb_mask |= (1 << (m.rgb - 1));
      }
    }

    // ===== DIGITAL PIN =====
    else {
      bool pressed = (digitalRead(pins[i].gpio) == LOW);
      if (m.invert) pressed = !pressed;

      if (m.type == 1) {
        if (pressed) buttons |= (1UL << m.id);
        if (pressed && m.rgb) rgb_mask |= (1 << (m.rgb - 1));
      }

      if (m.type == 2) { // digital axis
         int8_t out= pressed ? -127 : 127;
      //  if (m.invert){
        
    
 //out = pressed ? -127 : 127;  
        if (m.id < 6) axes[m.id] = out;
       // if (m.rgb && abs(out) > 64) rgb_mask |= (1 << (m.rgb - 1));
           if (pressed && m.rgb) rgb_mask |= (1 << (m.rgb - 1));
      }
    }
  }

  memcpy(packet.axes, axes, sizeof(axes));
  packet.buttons = buttons;
  packet.rgb = rgb_mask;

  esp_now_send(peerMac, (uint8_t*)&packet, sizeof(packet));
}

// =======================================================
//            ESP-NOW + Bluetooth Setup
// =======================================================

void onDataSent(const uint8_t*, esp_now_send_status_t) {}

void setupESPNow() {
  WiFi.mode(WIFI_STA);
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed!");
    return;
  }
  esp_now_register_send_cb(onDataSent);

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, peerMac, 6);
  peerInfo.encrypt = false;
  esp_now_add_peer(&peerInfo);
}

void setupBluetooth() {
  SerialBT.begin("GP3RS");
  Serial.println("Bluetooth ready");
}

// =======================================================
//                     MAIN SETUP/LOOP
// =======================================================

void setup() {
  Serial.begin(115200);
  delay(800);

  loadMapping();

  for (int i = 0; i < PIN_COUNT; i++)
    if (!pins[i].isAnalog)
      pinMode(pins[i].gpio, INPUT_PULLUP);

  setupESPNow();
  setupBluetooth();
}

unsigned long lastSend = 0;

void loop() {
  if (SerialBT.available()) {
    String cmd = SerialBT.readStringUntil('\n');
    cmd.trim();
    if (cmd.length()) handleBluetoothCommand(cmd);
  }

  if (millis() - lastSend > 25) {
    lastSend = millis();
    sendGamepad();
  }
}
*/