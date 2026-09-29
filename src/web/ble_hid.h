#pragma once
// Troll Bot — a BLE HID combo device (keyboard + consumer control + mouse) on NimBLE.
// The owner pairs it on purpose from the panel; afterwards the robot can toggle Caps Lock,
// nudge the volume or jiggle the mouse. Only the whitelisted HidAction set exists — the
// robot cannot type text or press anything else by design.
#include <Arduino.h>
#include "config.h"
#include "core/types.h"

namespace troll {

class BleHid {
 public:
  void begin(const char* deviceName);
  void setEnabled(bool on);                 // advertise / stop advertising and disconnect
  bool enabled() const { return enabled_; }
  void allowPairing(uint32_t ms);           // accept new bonds for this long
  bool pairingOpen() const;
  bool connected() const { return connected_; }
  void action(HidAction a);                 // thread-safe; no-op unless connected
  void forgetBonds();

 private:
  friend class BleHidCallbacks;
  void sendKey(uint8_t modifiers, uint8_t keycode);
  void sendConsumer(uint16_t usage);
  void sendMouse(int8_t dx, int8_t dy);
  bool     enabled_ = false;
  volatile bool connected_ = false;
  uint32_t pairingUntil_ = 0;
  void*    hid_ = nullptr;                  // NimBLEHIDDevice*
  void*    inKbd_ = nullptr;                // NimBLECharacteristic*
  void*    inConsumer_ = nullptr;
  void*    inMouse_ = nullptr;
  void*    server_ = nullptr;               // NimBLEServer*
  // --- private helpers / state
  void refreshAdvertising();                // start / stop advertising to match enabled_, bonds, window
  void disconnectAll();
  void perform(HidAction a);                // hid task: press + release with real gaps
  static void taskEntry(void* self);
  void run();
  QueueHandle_t q_ = nullptr;               // HidAction queue, drained by the hid task
  TaskHandle_t  task_ = nullptr;
  char          name_[32] = {0};
};

}  // namespace troll
