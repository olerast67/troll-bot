// Troll Bot — NVS persistence: the Settings blob (namespace "cfg") and the brain's
// key/value store (namespace "brain", IStore).
#include "settings_store.h"
#include <esp_random.h>
#include <memory>
#include <new>

namespace troll {

namespace {
// The blob is the version byte followed by struct Settings as it is in memory. The layout is
// APPEND-ONLY: new fields go to the end of the struct and keep SETTINGS_VERSION, so a blob
// written by an older firmware (shorter) or a newer one (longer) still loads. Bump the version
// only for an incompatible change (field removed, resized or reordered) and add a converter.
constexpr uint8_t     SETTINGS_VERSION = 2;
constexpr uint8_t     SETTINGS_VERSION_1 = 1;      // converted on load, see SettingsV1
constexpr const char* CFG_NAMESPACE    = "cfg";
constexpr const char* CFG_KEY          = "blob";
constexpr const char* PASSWORD_KEY     = "devpw";
constexpr const char* BRAIN_NAMESPACE  = "brain";
constexpr size_t      BLOB_SIZE        = 1 + sizeof(Settings);   // version byte + struct
constexpr size_t      BLOB_MAX_SIZE    = 2048;                   // sanity limit for a stored blob
constexpr size_t      PASSWORD_LEN     = 10;
// No i, l, o, 0, 1: the password is read from a 128 px screen and typed on a phone.
constexpr char        PASSWORD_CHARS[] = "abcdefghjkmnpqrstuvwxyz23456789";

char devicePassword_[PASSWORD_LEN + 1] = {0};

bool passwordLooksValid(const char* s) {
  if (strlen(s) != PASSWORD_LEN) return false;
  for (size_t i = 0; i < PASSWORD_LEN; i++) {
    if (strchr(PASSWORD_CHARS, s[i]) == nullptr) return false;
  }
  return true;
}

// Make sure every string in a freshly loaded struct is terminated, whatever the flash held.
void terminateStrings(Settings& s) {
  s.hostname[sizeof(s.hostname) - 1] = 0;
  s.wifiSsid[sizeof(s.wifiSsid) - 1] = 0;
  s.wifiPass[sizeof(s.wifiPass) - 1] = 0;
}

// The layout of a version 1 blob. Four of its fields belonged to features that no longer
// exist; they are kept here as padding of the right size and are dropped by the converter.
struct SettingsV1 {
  uint8_t  toxicity;
  bool     quietEnabled;
  uint8_t  quietFrom;
  uint8_t  quietTo;
  bool     soundEnabled;
  float    volume;
  bool     wheelsEnabled;
  bool     unused1;
  bool     unused2;
  bool     filmMode;
  uint16_t honeymoonMin;
  uint16_t sleepAfterMin;
  uint16_t deepSleepAfterMin;
  uint16_t cliffThreshold[3];
  uint16_t touchThresholdPct;
  int8_t   tzOffsetHours;
  char     hostname[32];
  char     wifiSsid[33];
  char     wifiPass[65];
  char     unused3[64];
  char     unused4[24];
};

void toV1(const Settings& s, SettingsV1& v) {
  memset(&v, 0, sizeof(v));
  v.toxicity          = s.toxicity;
  v.quietEnabled      = s.quietEnabled;
  v.quietFrom         = s.quietFrom;
  v.quietTo           = s.quietTo;
  v.soundEnabled      = s.soundEnabled;
  v.volume            = s.volume;
  v.wheelsEnabled     = s.wheelsEnabled;
  v.honeymoonMin      = s.honeymoonMin;
  v.sleepAfterMin     = s.sleepAfterMin;
  v.deepSleepAfterMin = s.deepSleepAfterMin;
  memcpy(v.cliffThreshold, s.cliffThreshold, sizeof(v.cliffThreshold));
  v.touchThresholdPct = s.touchThresholdPct;
  v.tzOffsetHours     = s.tzOffsetHours;
  memcpy(v.hostname, s.hostname, sizeof(v.hostname));
  memcpy(v.wifiSsid, s.wifiSsid, sizeof(v.wifiSsid));
  memcpy(v.wifiPass, s.wifiPass, sizeof(v.wifiPass));
}

void fromV1(const SettingsV1& v, Settings& s) {
  s.toxicity          = v.toxicity;
  s.quietEnabled      = v.quietEnabled;
  s.quietFrom         = v.quietFrom;
  s.quietTo           = v.quietTo;
  s.soundEnabled      = v.soundEnabled;
  s.volume            = v.volume;
  s.wheelsEnabled     = v.wheelsEnabled;
  s.honeymoonMin      = v.honeymoonMin;
  s.sleepAfterMin     = v.sleepAfterMin;
  s.deepSleepAfterMin = v.deepSleepAfterMin;
  memcpy(s.cliffThreshold, v.cliffThreshold, sizeof(s.cliffThreshold));
  s.touchThresholdPct = v.touchThresholdPct;
  s.tzOffsetHours     = v.tzOffsetHours;
  memcpy(s.hostname, v.hostname, sizeof(s.hostname));
  memcpy(s.wifiSsid, v.wifiSsid, sizeof(s.wifiSsid));
  memcpy(s.wifiPass, v.wifiPass, sizeof(s.wifiPass));
}

// What the build variant does not have cannot be switched on from the flash: a blob written
// by a Full firmware on a board that now runs Lite would otherwise ask for the wheels.
void forceVariant(Settings& s) {
#if !HAS_WHEELS
  s.wheelsEnabled = false;
#else
  (void)s;
#endif
}

// Values a damaged or foreign blob could carry are pulled back into their ranges.
void sanitize(Settings& s) {
  const Settings def;
  if (s.toxicity > 3) s.toxicity = def.toxicity;
  if (s.quietFrom > 23) s.quietFrom = def.quietFrom;
  if (s.quietTo > 23) s.quietTo = def.quietTo;
  if (!(s.volume >= 0.0f && s.volume <= 1.0f)) s.volume = def.volume;
  if (s.tzOffsetHours < -12 || s.tzOffsetHours > 14) s.tzOffsetHours = def.tzOffsetHours;
  if (s.touchThresholdPct < 101 || s.touchThresholdPct > 300) s.touchThresholdPct = def.touchThresholdPct;
  if (s.hostname[0] == 0) memcpy(s.hostname, def.hostname, sizeof(s.hostname));
}
}  // namespace

// ------------------------------------------------------------------ NvsStore ("brain")

bool NvsStore::begin() {
  if (open_) return true;
  open_ = prefs_.begin(BRAIN_NAMESPACE, false);
  if (!open_) log_e("nvs: cannot open namespace '%s'", BRAIN_NAMESPACE);
  return open_;
}

float NvsStore::getF(const char* key, float def) {
  if (!open_ || key == nullptr) return def;
  return prefs_.getFloat(key, def);
}

void NvsStore::putF(const char* key, float v) {
  if (!open_ || key == nullptr) return;
  if (prefs_.putFloat(key, v) == 0) log_w("nvs: putFloat '%s' failed", key);
}

int32_t NvsStore::getI(const char* key, int32_t def) {
  if (!open_ || key == nullptr) return def;
  return prefs_.getInt(key, def);
}

void NvsStore::putI(const char* key, int32_t v) {
  if (!open_ || key == nullptr) return;
  if (prefs_.putInt(key, v) == 0) log_w("nvs: putInt '%s' failed", key);
}

void NvsStore::clear() {
  if (!open_) return;
  if (prefs_.clear()) log_i("nvs: learning and mood cleared");
  else                log_w("nvs: clear failed");
}

// ------------------------------------------------------------------ Settings blob ("cfg")

bool loadSettings(Settings& s) {
  Preferences p;
  if (!p.begin(CFG_NAMESPACE, true)) {
    // First boot: the namespace does not exist yet. Defaults stay.
    log_i("settings: no saved settings, using defaults");
    return false;
  }
  const size_t stored = p.isKey(CFG_KEY) ? p.getBytesLength(CFG_KEY) : 0;
  if (stored < 2 || stored > BLOB_MAX_SIZE) {
    if (stored != 0) log_w("settings: blob size %u is not usable — keeping defaults", (unsigned)stored);
    else             log_i("settings: no saved settings, using defaults");
    p.end();
    return false;
  }
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[stored]);
  if (!buf) {
    log_e("settings: no memory for a %u byte blob — keeping defaults", (unsigned)stored);
    p.end();
    return false;
  }
  const size_t got = p.getBytes(CFG_KEY, buf.get(), stored);
  p.end();
  if (got != stored) {
    log_w("settings: short read (%u of %u) — keeping defaults", (unsigned)got, (unsigned)stored);
    return false;
  }
  const size_t have = stored - 1;
  if (buf[0] == SETTINGS_VERSION_1) {
    // Version 1: read it through its own layout, keep every field that still exists (Wi-Fi
    // credentials and hostname included) and write the blob back in the current layout, so
    // the fields that were dropped leave the flash.
    SettingsV1 old;
    toV1(s, old);                                      // defaults for what a short blob lacks
    memcpy(&old, buf.get() + 1, have < sizeof(old) ? have : sizeof(old));
    fromV1(old, s);
    terminateStrings(s);
    sanitize(s);
    forceVariant(s);
    s.filmMode = false;
    log_i("settings: converted from version 1 (host '%s', wifi '%s')", s.hostname, s.wifiSsid);
    if (!saveSettings(s)) log_w("settings: the converted settings could not be written back");
    return true;
  }
  if (buf[0] != SETTINGS_VERSION) {
    log_w("settings: version %u, firmware expects %u — keeping defaults", buf[0], SETTINGS_VERSION);
    return false;
  }
  // Append-only layout: take what both sides know. Fields this firmware added after the blob
  // was written keep the values the caller passed in (the defaults); fields written by a newer
  // firmware are ignored.
  const size_t take = have < sizeof(Settings) ? have : sizeof(Settings);
  memcpy(&s, buf.get() + 1, take);
  if (stored != BLOB_SIZE) {
    log_w("settings: blob is %u bytes, this firmware uses %u — took the first %u, the rest are defaults",
          (unsigned)stored, (unsigned)BLOB_SIZE, (unsigned)take);
  }
  terminateStrings(s);
  forceVariant(s);
  s.filmMode = false;   // a session flag: never survives a reboot, whatever the flash held
  log_i("settings: loaded (toxicity %u, host '%s', wifi '%s')", s.toxicity, s.hostname, s.wifiSsid);
  return true;
}

bool saveSettings(const Settings& s) {
  Preferences p;
  if (!p.begin(CFG_NAMESPACE, false)) {
    log_e("settings: cannot open namespace '%s'", CFG_NAMESPACE);
    return false;
  }
  // Film mode is a session flag: it is never written as ON, so a save made while filming
  // (settings form, cliff calibration) cannot switch quiet hours off for good.
  Settings stored = s;
  stored.filmMode = false;
  uint8_t buf[BLOB_SIZE];
  buf[0] = SETTINGS_VERSION;
  memcpy(buf + 1, &stored, sizeof(Settings));
  const size_t written = p.putBytes(CFG_KEY, buf, sizeof(buf));
  p.end();
  if (written != BLOB_SIZE) {
    log_e("settings: write failed (%u of %u bytes)", (unsigned)written, (unsigned)BLOB_SIZE);
    return false;
  }
  log_i("settings: saved");
  return true;
}

void resetSettings() {
  Preferences p;
  if (!p.begin(CFG_NAMESPACE, false)) return;
  if (p.isKey(CFG_KEY)) p.remove(CFG_KEY);   // the device password stays
  p.end();
  log_i("settings: reset to defaults (takes effect after reboot)");
}

// ------------------------------------------------------------------ device password ("cfg")

const char* devicePassword() {
  if (devicePassword_[0] != 0) return devicePassword_;

  char pw[PASSWORD_LEN + 1] = {0};
  Preferences p;
  const bool open = p.begin(CFG_NAMESPACE, false);
  if (open && p.isKey(PASSWORD_KEY)) p.getString(PASSWORD_KEY, pw, sizeof(pw));
  pw[PASSWORD_LEN] = 0;
  if (!passwordLooksValid(pw)) {
    for (size_t i = 0; i < PASSWORD_LEN; i++) {
      pw[i] = PASSWORD_CHARS[esp_random() % (sizeof(PASSWORD_CHARS) - 1)];
    }
    pw[PASSWORD_LEN] = 0;
    if (!open || p.putString(PASSWORD_KEY, pw) != PASSWORD_LEN) {
      log_e("settings: cannot store the device password, it will change on the next boot");
    } else {
      log_i("settings: new device password generated");
    }
  }
  if (open) p.end();
  memcpy(devicePassword_, pw, sizeof(devicePassword_));
  // The serial console is the fallback for a robot whose screen does not work yet.
  log_i("settings: device password '%s' (panel login, access point, OTA)", devicePassword_);
  return devicePassword_;
}

}  // namespace troll
