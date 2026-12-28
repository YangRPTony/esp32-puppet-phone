// ESP32 提线手机 — 阶段 1/2 固件
// ESP32-S3 通过 BLE HID 模拟「键盘 + 鼠标 + 媒体键」，电脑经串口(UART0, 115200)发文本指令控制。
//
// 为避免 iPhone 缓存旧描述符导致重新配对，键盘/鼠标/媒体键三个 Report 一次性全部声明。
//
// 串口协议（一行一条，\n 结束；回复 "OK ..." 或 "ERR ..."）:
//   PING                      -> OK PONG
//   STATUS                    -> OK connected=0/1 bonded=N
//   TYPE <文本>               打字（只支持 ASCII 可见字符）
//   KEY <组合键>              如: KEY enter / KEY cmd+space / KEY cmd+shift+h / KEY f5
//   MEDIA <名称>              playpause next prev volup voldown mute brightup brightdown achome
//   MOVE <dx> <dy>            鼠标相对移动（可超过 127，固件自动分步）
//   CLICK [left|right|middle] 点击
//   DOWN [btn] / UP [btn]     按下/松开鼠标键（用于拖动）
//   WHEEL <n>                 滚轮（正=向上）
//   UNPAIR                    清除所有配对信息并重新广播
//   VER                       固件版本

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>

// Arduino-ESP32 3.3.x 的 BLE 库在 ESP32-S3 上用 NimBLE 主机栈；兼容 Bluedroid 以防换核心版本
#if defined(CONFIG_NIMBLE_ENABLED)
#include "host/ble_gap.h"
#include "host/ble_store.h"
static int  bondCount()  { int n = 0; ble_store_util_count(BLE_STORE_OBJ_TYPE_OUR_SEC, &n); return n; }
static int  clearBonds() { int n = bondCount(); ble_store_clear(); return n; }
#else
#include "esp_gap_ble_api.h"
static int  bondCount()  { return esp_ble_get_bond_device_num(); }
static int  clearBonds() {
  int n = esp_ble_get_bond_device_num();
  if (n > 0) {
    esp_ble_bond_dev_t* list = (esp_ble_bond_dev_t*)malloc(sizeof(esp_ble_bond_dev_t) * n);
    if (list) {
      esp_ble_get_bond_device_list(&n, list);
      for (int i = 0; i < n; i++) esp_ble_remove_bond_device(list[i].bd_addr);
      free(list);
    }
  }
  return n;
}
#endif

#define FW_VERSION "puppet_hid 0.1.3"

// ---------- HID 报告描述符 ----------
static const uint8_t HID_REPORT_MAP[] = {
  // 键盘 (Report ID 1)
  0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
  0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
  0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
  0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
  0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
  0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
  0xC0,
  // 鼠标 (Report ID 2): 3 键 + X/Y/滚轮 相对 8 位
  0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00,
  0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
  0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
  0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
  0xC0, 0xC0,
  // 媒体键 (Report ID 3): 16 位 Usage
  0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x15, 0x00, 0x26, 0xFF, 0x03,
  0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0
};

// ---------- 全局状态 ----------
static BLEHIDDevice*       hid        = nullptr;
static BLECharacteristic*  inKeyboard = nullptr;
static BLECharacteristic*  inMouse    = nullptr;
static BLECharacteristic*  inConsumer = nullptr;
static volatile bool       g_connected = false;
static uint8_t             g_mouseButtons = 0;

static const uint8_t MOD_CTRL = 0x01, MOD_SHIFT = 0x02, MOD_ALT = 0x04, MOD_GUI = 0x08;

class ServerCB : public BLEServerCallbacks {
  void onConnect(BLEServer* s) override { g_connected = true; }
  void onDisconnect(BLEServer* s) override { g_connected = false; }
#if defined(CONFIG_NIMBLE_ENABLED)
  void onConnect(BLEServer* s, ble_gap_conn_desc* d) override { g_connected = true; }
  void onDisconnect(BLEServer* s, ble_gap_conn_desc* d) override { g_connected = false; }
#endif
};

// ---------- HID 发送 ----------
static void sendKeyboard(uint8_t mod, uint8_t key) {
  uint8_t r[8] = {mod, 0, key, 0, 0, 0, 0, 0};
  inKeyboard->setValue(r, sizeof(r));
  inKeyboard->notify();
}
static void releaseKeyboard() {
  uint8_t r[8] = {0};
  inKeyboard->setValue(r, sizeof(r));
  inKeyboard->notify();
}
static void tapKey(uint8_t mod, uint8_t key) {
  sendKeyboard(mod, key);
  delay(25);
  releaseKeyboard();
  delay(25);
}
static void sendMouse(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
  uint8_t r[4] = {buttons, (uint8_t)dx, (uint8_t)dy, (uint8_t)wheel};
  inMouse->setValue(r, sizeof(r));
  inMouse->notify();
}
static void sendConsumer(uint16_t usage) {
  uint8_t r[2] = {(uint8_t)(usage & 0xFF), (uint8_t)(usage >> 8)};
  inConsumer->setValue(r, sizeof(r));
  inConsumer->notify();
}

// ---------- ASCII -> HID (美式键盘布局) ----------
static bool asciiToHid(char c, uint8_t& mod, uint8_t& key) {
  mod = 0;
  if (c >= 'a' && c <= 'z') { key = 0x04 + (c - 'a'); return true; }
  if (c >= 'A' && c <= 'Z') { key = 0x04 + (c - 'A'); mod = MOD_SHIFT; return true; }
  if (c >= '1' && c <= '9') { key = 0x1E + (c - '1'); return true; }
  if (c == '0') { key = 0x27; return true; }
  const char* shifted = "!@#$%^&*()";
  for (int i = 0; i < 10; i++) if (c == shifted[i]) { key = (i == 9) ? 0x27 : 0x1E + i; mod = MOD_SHIFT; return true; }
  switch (c) {
    case '\n': key = 0x28; return true;
    case '\t': key = 0x2B; return true;
    case ' ':  key = 0x2C; return true;
    case '-':  key = 0x2D; return true;
    case '_':  key = 0x2D; mod = MOD_SHIFT; return true;
    case '=':  key = 0x2E; return true;
    case '+':  key = 0x2E; mod = MOD_SHIFT; return true;
    case '[':  key = 0x2F; return true;
    case '{':  key = 0x2F; mod = MOD_SHIFT; return true;
    case ']':  key = 0x30; return true;
    case '}':  key = 0x30; mod = MOD_SHIFT; return true;
    case '\\': key = 0x31; return true;
    case '|':  key = 0x31; mod = MOD_SHIFT; return true;
    case ';':  key = 0x33; return true;
    case ':':  key = 0x33; mod = MOD_SHIFT; return true;
    case '\'': key = 0x34; return true;
    case '"':  key = 0x34; mod = MOD_SHIFT; return true;
    case '`':  key = 0x35; return true;
    case '~':  key = 0x35; mod = MOD_SHIFT; return true;
    case ',':  key = 0x36; return true;
    case '<':  key = 0x36; mod = MOD_SHIFT; return true;
    case '.':  key = 0x37; return true;
    case '>':  key = 0x37; mod = MOD_SHIFT; return true;
    case '/':  key = 0x38; return true;
    case '?':  key = 0x38; mod = MOD_SHIFT; return true;
  }
  return false;
}

static bool namedKey(const String& n, uint8_t& key) {
  if (n.length() == 1) { uint8_t m; return asciiToHid(n[0], m, key); }
  struct E { const char* name; uint8_t code; };
  static const E t[] = {
    {"enter", 0x28}, {"return", 0x28}, {"esc", 0x29}, {"escape", 0x29},
    {"backspace", 0x2A}, {"tab", 0x2B}, {"space", 0x2C}, {"delete", 0x4C},
    {"right", 0x4F}, {"left", 0x50}, {"down", 0x51}, {"up", 0x52},
    {"home", 0x4A}, {"end", 0x4D}, {"pageup", 0x4B}, {"pagedown", 0x4E},
    {"f1", 0x3A}, {"f2", 0x3B}, {"f3", 0x3C}, {"f4", 0x3D}, {"f5", 0x3E}, {"f6", 0x3F},
    {"f7", 0x40}, {"f8", 0x41}, {"f9", 0x42}, {"f10", 0x43}, {"f11", 0x44}, {"f12", 0x45},
  };
  for (auto& e : t) if (n == e.name) { key = e.code; return true; }
  return false;
}

static bool modifierBit(const String& n, uint8_t& bit) {
  if (n == "ctrl" || n == "control") { bit = MOD_CTRL;  return true; }
  if (n == "shift")                  { bit = MOD_SHIFT; return true; }
  if (n == "alt" || n == "opt" || n == "option") { bit = MOD_ALT; return true; }
  if (n == "cmd" || n == "gui" || n == "win" || n == "meta" || n == "command") { bit = MOD_GUI; return true; }
  return false;
}

// ---------- 指令实现 ----------
static String doKey(String combo) {
  combo.toLowerCase();
  uint8_t mod = 0, key = 0; bool haveKey = false;
  int start = 0;
  while (start <= (int)combo.length()) {
    int p = combo.indexOf('+', start);
    String part = (p < 0) ? combo.substring(start) : combo.substring(start, p);
    part.trim();
    if (part.length() == 0 && p >= 0 && start == p) part = "+";   // "cmd++" 之类，视为 + 键
    uint8_t b;
    if (part.length() && modifierBit(part, b)) mod |= b;
    else if (part.length() && namedKey(part, key)) haveKey = true;
    else return "ERR unknown key: " + part;
    if (p < 0) break;
    start = p + 1;
  }
  if (!haveKey && mod == 0) return "ERR empty key";
  if (!haveKey) { sendKeyboard(mod, 0); delay(40); releaseKeyboard(); return "OK"; }
  tapKey(mod, key);
  return "OK";
}

static String doType(const String& text) {
  int skipped = 0;
  for (size_t i = 0; i < text.length(); i++) {
    uint8_t mod, key;
    if (!asciiToHid(text[i], mod, key)) { skipped++; continue; }
    tapKey(mod, key);
  }
  return skipped ? ("OK skipped_non_ascii=" + String(skipped)) : String("OK");
}

static String doMedia(String n) {
  n.toLowerCase();
  struct E { const char* name; uint16_t usage; };
  static const E t[] = {
    {"playpause", 0x00CD}, {"next", 0x00B5}, {"prev", 0x00B6}, {"volup", 0x00E9},
    {"voldown", 0x00EA}, {"mute", 0x00E2}, {"brightup", 0x006F}, {"brightdown", 0x0070},
    {"achome", 0x0223},
  };
  for (auto& e : t) if (n == e.name) { sendConsumer(e.usage); delay(40); sendConsumer(0); return "OK"; }
  return "ERR unknown media: " + n;
}

static uint8_t buttonMask(String n) {
  n.toLowerCase(); n.trim();
  if (n == "right") return 0x02;
  if (n == "middle") return 0x04;
  return 0x01;
}

static String doMove(int dx, int dy) {
  while (dx != 0 || dy != 0) {
    int sx = constrain(dx, -127, 127), sy = constrain(dy, -127, 127);
    sendMouse(g_mouseButtons, (int8_t)sx, (int8_t)sy, 0);
    dx -= sx; dy -= sy;
    delay(8);
  }
  return "OK";
}

static String doUnpair() {
  int n = clearBonds();
  return "OK removed_bonds=" + String(n);
}

static void handleLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  cmd.toUpperCase();

  if (cmd == "PING")  { Serial.println("OK PONG"); return; }
  if (cmd == "VER")   { Serial.println(String("OK ") + FW_VERSION); return; }
  if (cmd == "STATUS") {
    Serial.println("OK connected=" + String(g_connected ? 1 : 0) + " bonded=" + String(bondCount()));
    return;
  }
  if (cmd == "UNPAIR") { String r = doUnpair(); Serial.println(r); return; }

  // 以下指令需要已连接
  if (!g_connected) { Serial.println("ERR not_connected"); return; }

  if (cmd == "TYPE")  { Serial.println(doType(arg)); return; }
  if (cmd == "KEY")   { Serial.println(doKey(arg)); return; }
  if (cmd == "MEDIA") { Serial.println(doMedia(arg)); return; }
  if (cmd == "MOVE") {
    int dx = 0, dy = 0;
    if (sscanf(arg.c_str(), "%d %d", &dx, &dy) != 2) { Serial.println("ERR usage: MOVE dx dy"); return; }
    Serial.println(doMove(dx, dy)); return;
  }
  if (cmd == "CLICK") {
    uint8_t m = buttonMask(arg);
    sendMouse(g_mouseButtons | m, 0, 0, 0); delay(40);
    sendMouse(g_mouseButtons & ~m, 0, 0, 0);
    Serial.println("OK"); return;
  }
  if (cmd == "DOWN") { g_mouseButtons |= buttonMask(arg);  sendMouse(g_mouseButtons, 0, 0, 0); Serial.println("OK"); return; }
  if (cmd == "UP")   { g_mouseButtons &= ~buttonMask(arg); sendMouse(g_mouseButtons, 0, 0, 0); Serial.println("OK"); return; }
  if (cmd == "WHEEL") {
    int n = arg.toInt();
    while (n != 0) { int s = constrain(n, -127, 127); sendMouse(g_mouseButtons, 0, 0, (int8_t)s); n -= s; delay(8); }
    Serial.println("OK"); return;
  }
  Serial.println("ERR unknown_command");
}

// ---------- 初始化 ----------
void setup() {
  Serial.begin(115200);
  delay(300);

  BLEDevice::init("ThirdHand Keyboard");
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new ServerCB());
  server->advertiseOnDisconnect(true);   // 断开后自动重新广播

  hid = new BLEHIDDevice(server);
  inKeyboard = hid->inputReport(1);
  inMouse    = hid->inputReport(2);
  inConsumer = hid->inputReport(3);
  hid->outputReport(1);  // 键盘 LED 输出报告

  hid->manufacturer()->setValue("ThirdHand");
  hid->pnp(0x02, 0xe502, 0xa111, 0x0210);
  hid->hidInfo(0x00, 0x01);
  hid->reportMap((uint8_t*)HID_REPORT_MAP, sizeof(HID_REPORT_MAP));
  hid->startServices();

  BLESecurity* sec = new BLESecurity();
  sec->setAuthenticationMode(ESP_LE_AUTH_REQ_SC_BOND);
  sec->setCapability(ESP_IO_CAP_NONE);
  sec->setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);

  // 广播包只有 31 字节：flags + 外观 + HID 服务 UUID 放广播包，设备名放扫描响应包，避免超长导致广播启动失败
  BLEAdvertising* adv = server->getAdvertising();
  BLEAdvertisementData advData, scanData;
  advData.setFlags(0x06);  // LE General Discoverable + BR/EDR not supported
  advData.setAppearance(0x03C1);  // HID keyboard
  advData.setCompleteServices(hid->hidService()->getUUID());
  scanData.setName("ThirdHand Keyboard");
  adv->setAdvertisementData(advData);
  adv->setScanResponseData(scanData);
  bool advOk = adv->start();

  hid->setBatteryLevel(100);
#if defined(CONFIG_NIMBLE_ENABLED)
  Serial.printf("ADV start=%d advertising=%d\n", advOk ? 1 : 0, adv->isAdvertising() ? 1 : 0);
#else
  Serial.printf("ADV start=%d\n", advOk ? 1 : 0);
#endif
  Serial.println("OK READY " FW_VERSION);
}

void loop() {
  static String buf;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n') { handleLine(buf); buf = ""; }
    else if (c != '\r') { if (buf.length() < 512) buf += c; }
  }
  delay(2);
}
