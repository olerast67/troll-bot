// Troll Bot — HLK-LD2410C 24 GHz presence radar on UART1, 256000 baud.
// Frames: F4 F3 F2 F1 | len(2, LE) | payload | F8 F7 F6 F5. Basic report payload (13 bytes):
//   02 | AA | state | movDist(2) | movEnergy | statDist(2) | statEnergy | detDist(2) | 55 | 00
// Engineering report (type 01) starts the same way and is longer; we read the same fields.
#include "radar.h"

namespace troll {

namespace {
HardwareSerial radarSerial(1);

constexpr uint8_t HEADER[4] = {0xF4, 0xF3, 0xF2, 0xF1};
constexpr uint8_t FOOTER[4] = {0xF8, 0xF7, 0xF6, 0xF5};
// "End configuration" command: FD FC FB FA | 02 00 | FE 00 | 04 03 02 01.
constexpr uint8_t END_CONFIG[] = {0xFD, 0xFC, 0xFB, 0xFA, 0x02, 0x00, 0xFE, 0x00, 0x04, 0x03, 0x02, 0x01};

constexpr uint8_t  REPORT_BASIC       = 0x02;
constexpr uint8_t  REPORT_ENGINEERING = 0x01;
constexpr uint8_t  REPORT_HEAD        = 0xAA;
constexpr uint8_t  REPORT_MIN_LEN     = 13;
constexpr uint16_t MAX_BYTES_PER_UPDATE = 256;  // keeps the 100 Hz loop bounded
constexpr size_t   RX_BUFFER          = 512;
constexpr uint16_t MAX_DIST_CM        = 800;    // the module's reach; anything above is junk
}  // namespace

void Radar::begin() {
  radarSerial.setRxBufferSize(RX_BUFFER);   // must precede begin()
  radarSerial.begin(RADAR_BAUD, SERIAL_8N1, PIN_RADAR_RX, PIN_RADAR_TX);
  // A previous session may have left the module in configuration mode; this is harmless otherwise.
  radarSerial.write(END_CONFIG, sizeof(END_CONFIG));
  resetParser();
  ok_ = present_ = moving_ = false;
  distCm_ = 0;
  energy_ = 0;
  lastFrame_ = 0;
  frames_ = 0;
  startedAt_ = millis();
  everOk_ = missingLogged_ = false;
  log_i("radar: UART1 %u baud on RX %u / TX %u", (unsigned)RADAR_BAUD, PIN_RADAR_RX, PIN_RADAR_TX);
}

void Radar::resetParser() {
  stage_ = 0;
  match_ = 0;
  len_   = 0;
  n_     = 0;
}

void Radar::feed(uint8_t b) {
  switch (stage_) {
    case 0:   // header
      if (b == HEADER[match_]) {
        if (++match_ == 4) { stage_ = 1; n_ = 0; }
      } else {
        match_ = (b == HEADER[0]) ? 1 : 0;
      }
      break;
    case 1:   // two length bytes, little-endian
      buf_[n_++] = b;
      if (n_ == 2) {
        const uint16_t len = (uint16_t)buf_[0] | ((uint16_t)buf_[1] << 8);
        if (len == 0 || len > sizeof(buf_)) {
          resetParser();
        } else {
          len_ = (uint8_t)len;
          n_ = 0;
          stage_ = 2;
        }
      }
      break;
    case 2:   // payload
      buf_[n_++] = b;
      if (n_ >= len_) { stage_ = 3; match_ = 0; }
      break;
    case 3:   // footer
      if (b == FOOTER[match_]) {
        if (++match_ == 4) {
          parseFrame(buf_, len_);
          resetParser();
        }
      } else {
        resetParser();
        if (b == HEADER[0]) match_ = 1;
      }
      break;
    default:
      resetParser();
      break;
  }
}

void Radar::parseFrame(const uint8_t* p, uint8_t len) {
  if (len < REPORT_MIN_LEN) return;
  if (p[0] != REPORT_BASIC && p[0] != REPORT_ENGINEERING) return;
  if (p[1] != REPORT_HEAD) return;

  const uint8_t  state    = p[2];
  const uint16_t movDist  = (uint16_t)p[3] | ((uint16_t)p[4] << 8);
  const uint8_t  movE     = p[5];
  const uint16_t statDist = (uint16_t)p[6] | ((uint16_t)p[7] << 8);
  const uint8_t  statE    = p[8];
  const uint16_t detDist  = (uint16_t)p[9] | ((uint16_t)p[10] << 8);

  present_ = (state & 0x03) != 0;
  moving_  = (state & 0x01) != 0;

  uint16_t dist = 0;
  if (present_) {
    if ((state & 0x01) && movE > 0 && movDist > 0) dist = movDist;
    if ((state & 0x02) && statE > 0 && statDist > 0 && (dist == 0 || statDist < dist)) dist = statDist;
    if (dist == 0) dist = detDist;
    if (dist > MAX_DIST_CM) dist = MAX_DIST_CM;
  }
  distCm_ = dist;
  energy_ = present_ ? (movE > statE ? movE : statE) : 0;
  lastFrame_ = now_ ? now_ : 1;
  frames_++;
}

void Radar::update(uint32_t now) {
  now_ = now;
  uint16_t budget = MAX_BYTES_PER_UPDATE;
  while (budget-- && radarSerial.available() > 0) {
    const int c = radarSerial.read();
    if (c < 0) break;
    feed((uint8_t)c);
  }

  const bool ok = lastFrame_ != 0 && now - lastFrame_ < RADAR_TIMEOUT_MS;
  if (ok != ok_) {
    if (ok) {
      log_i("radar: frames arriving (%u so far)", (unsigned)frames_);
      everOk_ = true;
    } else {
      log_w("radar: no frames for %u ms — owner presence falls back to touch/sound", (unsigned)RADAR_TIMEOUT_MS);
    }
    ok_ = ok;
  }
  if (!ok_) {
    present_ = moving_ = false;
    distCm_ = 0;
    energy_ = 0;
    if (!everOk_ && !missingLogged_ && now - startedAt_ >= RADAR_TIMEOUT_MS) {
      missingLogged_ = true;
      log_w("radar: nothing received since boot — LD2410C absent or miswired (RX %u / TX %u)", PIN_RADAR_RX,
            PIN_RADAR_TX);
    }
  }
}

}  // namespace troll
