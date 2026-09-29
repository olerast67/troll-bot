// Troll Bot — BLE HID combo device (keyboard + consumer control + mouse) on NimBLE-Arduino 2.x.
//
// Pairing policy: advertise only when enabled and either a host is already bonded or the panel
// opened the pairing window. A host that connects outside the window without a bond is dropped.
// Only the whitelisted HidAction set exists: there is no way to type text from anywhere.
//
// action() is called from the brain task and must not block, so it just queues; a small task
// performs the press / release sequence with proper gaps between the reports.
#include "ble_hid.h"
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>

namespace troll {

namespace {
constexpr uint8_t  REPORT_ID_KEYBOARD  = 1;
constexpr uint8_t  REPORT_ID_CONSUMER  = 2;
constexpr uint8_t  REPORT_ID_MOUSE     = 3;
constexpr uint16_t APPEARANCE_KEYBOARD = 0x03C1;
constexpr uint32_t KEY_HOLD_MS         = 30;
constexpr uint32_t MOUSE_STEP_MS       = 40;
constexpr uint8_t  HID_QUEUE_LEN       = 8;
constexpr uint32_t HID_TASK_STACK      = 3072;
constexpr uint8_t  HID_TASK_PRIO       = 1;

// Keyboard usage ids and consumer usages (USB HID Usage Tables).
constexpr uint8_t  KEY_CAPS_LOCK    = 0x39;
constexpr uint8_t  KEY_SCROLL_LOCK  = 0x47;
constexpr uint16_t CONSUMER_MUTE    = 0x00E2;
constexpr uint16_t CONSUMER_VOL_UP  = 0x00E9;
constexpr uint16_t CONSUMER_VOL_DN  = 0x00EA;
constexpr int8_t   JIGGLE_PX        = 2;

// Combo report map: id 1 keyboard (8-byte input, 1-byte LED output), id 2 consumer (16-bit
// usage), id 3 mouse (3 buttons, x, y). Non-const because NimBLE's setter takes uint8_t*.
uint8_t REPORT_MAP[] = {
  // ---- keyboard, report id 1
  0x05, 0x01,        // Usage Page (Generic Desktop)
  0x09, 0x06,        // Usage (Keyboard)
  0xA1, 0x01,        // Collection (Application)
  0x85, REPORT_ID_KEYBOARD,
  0x05, 0x07,        //   Usage Page (Key Codes)
  0x19, 0xE0,        //   Usage Minimum (Left Control)
  0x29, 0xE7,        //   Usage Maximum (Right GUI)
  0x15, 0x00,        //   Logical Minimum (0)
  0x25, 0x01,        //   Logical Maximum (1)
  0x75, 0x01,        //   Report Size (1)
  0x95, 0x08,        //   Report Count (8)
  0x81, 0x02,        //   Input (Data, Variable, Absolute) — modifiers
  0x95, 0x01,        //   Report Count (1)
  0x75, 0x08,        //   Report Size (8)
  0x81, 0x01,        //   Input (Constant) — reserved byte
  0x95, 0x05,        //   Report Count (5)
  0x75, 0x01,        //   Report Size (1)
  0x05, 0x08,        //   Usage Page (LEDs)
  0x19, 0x01,        //   Usage Minimum (Num Lock)
  0x29, 0x05,        //   Usage Maximum (Kana)
  0x91, 0x02,        //   Output (Data, Variable, Absolute) — LEDs
  0x95, 0x01,        //   Report Count (1)
  0x75, 0x03,        //   Report Size (3)
  0x91, 0x01,        //   Output (Constant) — LED padding
  0x95, 0x06,        //   Report Count (6)
  0x75, 0x08,        //   Report Size (8)
  0x15, 0x00,        //   Logical Minimum (0)
  0x25, 0x65,        //   Logical Maximum (101)
  0x05, 0x07,        //   Usage Page (Key Codes)
  0x19, 0x00,        //   Usage Minimum (0)
  0x29, 0x65,        //   Usage Maximum (101)
  0x81, 0x00,        //   Input (Data, Array) — 6 key slots
  0xC0,              // End Collection
  // ---- consumer control, report id 2
  0x05, 0x0C,        // Usage Page (Consumer)
  0x09, 0x01,        // Usage (Consumer Control)
  0xA1, 0x01,        // Collection (Application)
  0x85, REPORT_ID_CONSUMER,
  0x15, 0x00,        //   Logical Minimum (0)
  0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
  0x19, 0x00,        //   Usage Minimum (0)
  0x2A, 0xFF, 0x03,  //   Usage Maximum (1023)
  0x75, 0x10,        //   Report Size (16)
  0x95, 0x01,        //   Report Count (1)
  0x81, 0x00,        //   Input (Data, Array)
  0xC0,              // End Collection
  // ---- mouse, report id 3
  0x05, 0x01,        // Usage Page (Generic Desktop)
  0x09, 0x02,        // Usage (Mouse)
  0xA1, 0x01,        // Collection (Application)
  0x85, REPORT_ID_MOUSE,
  0x09, 0x01,        //   Usage (Pointer)
  0xA1, 0x00,        //   Collection (Physical)
  0x05, 0x09,        //     Usage Page (Buttons)
  0x19, 0x01,        //     Usage Minimum (1)
  0x29, 0x03,        //     Usage Maximum (3)
  0x15, 0x00,        //     Logical Minimum (0)
  0x25, 0x01,        //     Logical Maximum (1)
  0x95, 0x03,        //     Report Count (3)
  0x75, 0x01,        //     Report Size (1)
  0x81, 0x02,        //     Input (Data, Variable, Absolute) — buttons
  0x95, 0x01,        //     Report Count (1)
  0x75, 0x05,        //     Report Size (5)
  0x81, 0x03,        //     Input (Constant) — padding
  0x05, 0x01,        //     Usage Page (Generic Desktop)
  0x09, 0x30,        //     Usage (X)
  0x09, 0x31,        //     Usage (Y)
  0x15, 0x81,        //     Logical Minimum (-127)
  0x25, 0x7F,        //     Logical Maximum (127)
  0x75, 0x08,        //     Report Size (8)
  0x95, 0x02,        //     Report Count (2)
  0x81, 0x06,        //     Input (Data, Variable, Relative)
  0xC0,              //   End Collection
  0xC0               // End Collection
};

inline NimBLEServer*         server(void* p) { return static_cast<NimBLEServer*>(p); }
inline NimBLEHIDDevice*      hidDev(void* p) { return static_cast<NimBLEHIDDevice*>(p); }
inline NimBLECharacteristic* chr(void* p)    { return static_cast<NimBLECharacteristic*>(p); }
}  // namespace

// ------------------------------------------------------------------ server callbacks

class BleHidCallbacks : public NimBLEServerCallbacks {
 public:
  explicit BleHidCallbacks(BleHid& owner) : owner_(owner) {}

  void onConnect(NimBLEServer* srv, NimBLEConnInfo& info) override {
    const bool bonded = NimBLEDevice::isBonded(info.getIdAddress());
    if (!owner_.enabled_ || (!bonded && !owner_.pairingOpen())) {
      log_w("ble: %s connected outside the pairing window, dropping", info.getAddress().toString().c_str());
      srv->disconnect(info);
      return;
    }
    owner_.connected_ = true;
    log_i("ble: host %s connected (%s)", info.getAddress().toString().c_str(), bonded ? "bonded" : "new, pairing");
  }

  void onDisconnect(NimBLEServer* srv, NimBLEConnInfo& info, int reason) override {
    (void)srv; (void)info;
    owner_.connected_ = false;
    log_i("ble: host disconnected (reason %d)", reason);
    owner_.refreshAdvertising();
  }

  void onAuthenticationComplete(NimBLEConnInfo& info) override {
    if (!info.isEncrypted()) {
      log_w("ble: link not encrypted, dropping");
      NimBLEServer* srv = NimBLEDevice::getServer();
      if (srv) srv->disconnect(info);
      return;
    }
    log_i("ble: secured with %s%s", info.getIdAddress().toString().c_str(), info.isBonded() ? ", bonded" : "");
  }

 private:
  BleHid& owner_;
};

// ------------------------------------------------------------------ BleHid

void BleHid::begin(const char* deviceName) {
  if (hid_ != nullptr) return;
  strncpy(name_, deviceName ? deviceName : "Troll", sizeof(name_) - 1);
  name_[sizeof(name_) - 1] = 0;

  NimBLEDevice::init(std::string(name_));
  NimBLEDevice::setSecurityAuth(true, false, true);          // bonding, no MITM, secure connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);  // "Just Works"

  NimBLEServer* srv = NimBLEDevice::createServer();
  srv->setCallbacks(new BleHidCallbacks(*this), true);
  srv->advertiseOnDisconnect(false);                          // refreshAdvertising() decides
  server_ = srv;

  NimBLEHIDDevice* hid = new NimBLEHIDDevice(srv);
  hid->setManufacturer("Troll");
  hid->setPnp(0x01, 0x02E5, 0x0001, 0x0100);                  // Bluetooth SIG id source, Espressif (the module maker)
  hid->setHidInfo(0x00, 0x01);                                // country 0, remote wake
  hid->setReportMap(REPORT_MAP, sizeof(REPORT_MAP));
  inKbd_      = hid->getInputReport(REPORT_ID_KEYBOARD);
  hid->getOutputReport(REPORT_ID_KEYBOARD);                   // LED state from the host, ignored
  inConsumer_ = hid->getInputReport(REPORT_ID_CONSUMER);
  inMouse_    = hid->getInputReport(REPORT_ID_MOUSE);
  hid->setBatteryLevel(100);
  hid_ = hid;

  srv->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setAppearance(APPEARANCE_KEYBOARD);
  adv->addServiceUUID(hid->getHidService()->getUUID());
  adv->setName(std::string(name_));
  adv->enableScanResponse(true);

  q_ = xQueueCreate(HID_QUEUE_LEN, sizeof(HidAction));
  if (q_ == nullptr) log_e("ble: action queue allocation failed");
  else xTaskCreatePinnedToCore(taskEntry, "blehid", HID_TASK_STACK, this, HID_TASK_PRIO, &task_, CORE_NETWORK);

  log_i("ble: HID device '%s' ready, %d bond(s) stored", name_, NimBLEDevice::getNumBonds());
}

void BleHid::setEnabled(bool on) {
  const bool was = enabled_;
  enabled_ = on;
  if (!on) {
    if (was) log_i("ble: disabled");
    disconnectAll();
  } else if (!was) {
    log_i("ble: enabled");
  }
  refreshAdvertising();
}

void BleHid::allowPairing(uint32_t ms) {
  if (ms == 0) {
    pairingUntil_ = 0;
    log_i("ble: pairing window closed");
  } else {
    uint32_t until = millis() + ms;
    if (until == 0) until = 1;                                // 0 means "closed"
    pairingUntil_ = until;
    log_i("ble: pairing window open for %u s", (unsigned)(ms / 1000));
    // Restart so a duration-limited advertisement picks up the new window.
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    if (adv && adv->isAdvertising()) adv->stop();
  }
  refreshAdvertising();
}

bool BleHid::pairingOpen() const {
  if (pairingUntil_ == 0) return false;
  return (int32_t)(millis() - pairingUntil_) < 0;
}

void BleHid::action(HidAction a) {
  if (!enabled_ || !connected_ || q_ == nullptr) return;
  if (a == HidAction::None || a >= HidAction::_Count) return;
  if (xQueueSend(q_, &a, 0) != pdTRUE) log_w("ble: action queue full");
}

void BleHid::forgetBonds() {
  NimBLEDevice::deleteAllBonds();
  disconnectAll();
  log_i("ble: all bonds deleted");
  refreshAdvertising();
}

// ------------------------------------------------------------------ private

void BleHid::refreshAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv == nullptr) return;
  const bool bonds   = NimBLEDevice::getNumBonds() > 0;
  const bool pairing = pairingOpen();
  const bool want    = enabled_ && !connected_ && (bonds || pairing);
  const bool active  = adv->isAdvertising();

  if (want && !active) {
    // Without a bond the advertisement lives exactly as long as the window.
    const uint32_t duration = bonds ? 0 : (uint32_t)(pairingUntil_ - millis());
    if (adv->start(duration)) {
      log_i("ble: advertising as '%s' (%s)", name_, pairing ? "pairing open" : "bonded hosts only");
    } else {
      log_w("ble: advertising start failed");
    }
  } else if (!want && active) {
    adv->stop();
    log_i("ble: advertising stopped");
  }
}

void BleHid::disconnectAll() {
  NimBLEServer* srv = server(server_);
  if (srv == nullptr) return;
  for (uint8_t i = srv->getConnectedCount(); i > 0; --i) srv->disconnect(srv->getPeerInfo(i - 1));
}

void BleHid::taskEntry(void* self) {
  static_cast<BleHid*>(self)->run();
}

void BleHid::run() {
  HidAction a;
  for (;;) {
    if (xQueueReceive(q_, &a, portMAX_DELAY) != pdTRUE) continue;
    if (!enabled_ || !connected_) continue;                   // host left while it was queued
    perform(a);
  }
}

void BleHid::perform(HidAction a) {
  switch (a) {
    case HidAction::CapsLockToggle:
      sendKey(0, KEY_CAPS_LOCK);   vTaskDelay(pdMS_TO_TICKS(KEY_HOLD_MS)); sendKey(0, 0);
      break;
    case HidAction::ScrollLockToggle:
      sendKey(0, KEY_SCROLL_LOCK); vTaskDelay(pdMS_TO_TICKS(KEY_HOLD_MS)); sendKey(0, 0);
      break;
    case HidAction::VolumeDown:
      sendConsumer(CONSUMER_VOL_DN); vTaskDelay(pdMS_TO_TICKS(KEY_HOLD_MS)); sendConsumer(0);
      break;
    case HidAction::VolumeUp:
      sendConsumer(CONSUMER_VOL_UP); vTaskDelay(pdMS_TO_TICKS(KEY_HOLD_MS)); sendConsumer(0);
      break;
    case HidAction::MuteToggle:
      sendConsumer(CONSUMER_MUTE);   vTaskDelay(pdMS_TO_TICKS(KEY_HOLD_MS)); sendConsumer(0);
      break;
    case HidAction::MouseJiggle:
      sendMouse(JIGGLE_PX, 0); vTaskDelay(pdMS_TO_TICKS(MOUSE_STEP_MS)); sendMouse((int8_t)-JIGGLE_PX, 0);
      break;
    default:
      return;
  }
  log_i("ble: action %u sent", (unsigned)a);
}

void BleHid::sendKey(uint8_t modifiers, uint8_t keycode) {
  NimBLECharacteristic* c = chr(inKbd_);
  if (c == nullptr) return;
  const uint8_t report[8] = {modifiers, 0, keycode, 0, 0, 0, 0, 0};
  c->setValue(report, sizeof(report));
  c->notify();
}

void BleHid::sendConsumer(uint16_t usage) {
  NimBLECharacteristic* c = chr(inConsumer_);
  if (c == nullptr) return;
  const uint8_t report[2] = {(uint8_t)(usage & 0xFF), (uint8_t)(usage >> 8)};
  c->setValue(report, sizeof(report));
  c->notify();
}

void BleHid::sendMouse(int8_t dx, int8_t dy) {
  NimBLECharacteristic* c = chr(inMouse_);
  if (c == nullptr) return;
  const uint8_t report[3] = {0, (uint8_t)dx, (uint8_t)dy};
  c->setValue(report, sizeof(report));
  c->notify();
}

}  // namespace troll
