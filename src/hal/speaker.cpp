// Troll Bot — MAX98357A on I2S. WAV streaming from LittleFS, chunked and abortable.
//
// The I2S peripheral runs at AUDIO_SAMPLE_RATE, 16-bit mono, from begin() onwards; between
// sounds the driver's auto-clear feeds zeros, so the amp never sees a dangling clock. play()
// walks the RIFF chunk list (an editor may leave LIST/INFO or fact chunks before "data"),
// then streams 1024-sample chunks from a PSRAM buffer with the volume applied in software.
#include "speaker.h"
#include <ESP_I2S.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <string.h>

namespace troll {

namespace {

constexpr size_t   kChunkSamples = 1024;                          // 64 ms at 16 kHz
constexpr size_t   kChunkBytes   = kChunkSamples * sizeof(int16_t);
constexpr uint32_t kTailMs       = 60;      // silence after a file: no click, DMA drained
constexpr int32_t  kGainOne      = 256;     // 8.8 fixed-point gain

constexpr uint16_t kWavPcm        = 1;
constexpr uint16_t kWavExtensible = 0xFFFE;

I2SClass s_i2s;                             // the one I2S port the speaker owns

struct WavInfo {
  uint32_t dataOffset = 0;
  uint32_t dataBytes  = 0;
  uint32_t rate       = 0;
  uint16_t format     = 0;
  uint16_t channels   = 0;
  uint16_t bits       = 0;
};

inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Parses the RIFF/WAVE header. Chunks are walked in order; "fmt " must come before "data".
// Leaves the file positioned anywhere — the caller seeks to dataOffset.
bool parseWav(fs::File& f, WavInfo& w) {
  uint8_t hdr[12];
  if (f.read(hdr, sizeof(hdr)) != sizeof(hdr)) return false;
  if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) return false;

  const uint32_t fileSize = f.size();
  uint32_t pos = 12;
  bool haveFmt = false;
  while (pos + 8 <= fileSize) {
    uint8_t ch[8];
    if (!f.seek(pos) || f.read(ch, sizeof(ch)) != sizeof(ch)) return false;
    const uint32_t size = le32(ch + 4);
    const uint32_t avail = fileSize - (pos + 8);

    if (memcmp(ch, "fmt ", 4) == 0) {
      if (size < 16 || size > avail) return false;
      uint8_t fmt[16];
      if (f.read(fmt, sizeof(fmt)) != sizeof(fmt)) return false;
      w.format   = le16(fmt + 0);
      w.channels = le16(fmt + 2);
      w.rate     = le32(fmt + 4);
      w.bits     = le16(fmt + 14);
      if (w.format == kWavExtensible && size >= 40) {
        uint8_t ext[10];                        // chunk bytes 16..25; the real tag sits at 24..25
        if (f.read(ext, sizeof(ext)) != sizeof(ext)) return false;
        w.format = le16(ext + 8);
      }
      haveFmt = true;
    } else if (memcmp(ch, "data", 4) == 0) {
      if (!haveFmt) return false;
      w.dataOffset = pos + 8;
      // Streaming writers leave 0 or 0xFFFFFFFF here; a truncated file claims more than it has.
      w.dataBytes = (size == 0 || size > avail) ? avail : size;
      return true;
    } else if (size > avail) {
      return false;                             // malformed chunk, do not walk off the file
    }
    pos += 8 + size + (size & 1u);              // chunks are word-aligned
  }
  return false;
}

}  // namespace

bool Speaker::begin() {
  if (ok_) return true;

  if (buf_ == nullptr) {
    buf_ = static_cast<int16_t*>(heap_caps_malloc(kChunkBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (buf_ == nullptr) {
      log_w("speaker: no PSRAM for the chunk buffer, using internal RAM");
      buf_ = static_cast<int16_t*>(malloc(kChunkBytes));
    }
    if (buf_ == nullptr) {
      log_e("speaker: chunk buffer allocation failed — buzzer only");
      return false;
    }
  }

  s_i2s.setPins(PIN_I2S_BCLK, PIN_I2S_LRC, PIN_I2S_DOUT, -1, -1);
  if (!s_i2s.begin(I2S_MODE_STD, AUDIO_SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO)) {
    log_e("speaker: I2S init failed (BCLK %d LRC %d DOUT %d) — buzzer only", PIN_I2S_BCLK,
          PIN_I2S_LRC, PIN_I2S_DOUT);
    return false;
  }
  i2s_ = &s_i2s;
  ok_ = true;
  writeSilence(kTailMs);                        // the amp wakes up on a clean zero line
  log_i("speaker: I2S %u Hz mono 16-bit, wavs in %s%s", (unsigned)AUDIO_SAMPLE_RATE, AUDIO_DIR,
        LittleFS.mountpoint() ? "" : " (LittleFS not mounted)");
  return true;
}

void Speaker::setVolume(float v) {
  volume_ = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

bool Speaker::exists(const char* path) const {
  if (path == nullptr || LittleFS.mountpoint() == nullptr) return false;
  return LittleFS.exists(path);
}

void Speaker::writeSilence(uint32_t ms) {
  if (!ok_ || i2s_ == nullptr || buf_ == nullptr) return;
  I2SClass& i2s = *static_cast<I2SClass*>(i2s_);
  memset(buf_, 0, kChunkBytes);
  uint32_t left = (uint32_t)AUDIO_SAMPLE_RATE * ms / 1000u;
  while (left > 0) {
    const size_t n = left < kChunkSamples ? left : kChunkSamples;
    const size_t bytes = n * sizeof(int16_t);
    if (i2s.write(reinterpret_cast<const uint8_t*>(buf_), bytes) != bytes) break;
    left -= n;
  }
}

bool Speaker::play(const char* path) {
  if (!ok_ || i2s_ == nullptr || buf_ == nullptr || path == nullptr) return false;
  if (LittleFS.mountpoint() == nullptr) return false;

  fs::File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory()) {
    log_w("speaker: %s missing", path);
    return false;
  }
  WavInfo w;
  if (!parseWav(f, w)) {
    log_w("speaker: %s is not a RIFF/WAVE file with fmt + data chunks", path);
    return false;
  }
  if (w.format != kWavPcm || w.channels != 1 || w.bits != 16) {
    log_w("speaker: %s must be PCM 16-bit mono (format %u, channels %u, bits %u)", path,
          (unsigned)w.format, (unsigned)w.channels, (unsigned)w.bits);
    return false;
  }
  if (w.rate != (uint32_t)AUDIO_SAMPLE_RATE) {
    log_w("speaker: %s is %u Hz, playing as-is at %u Hz", path, (unsigned)w.rate,
          (unsigned)AUDIO_SAMPLE_RATE);
  }
  if (!f.seek(w.dataOffset)) {
    log_w("speaker: %s seek to data failed", path);
    return false;
  }

  I2SClass& i2s = *static_cast<I2SClass*>(i2s_);
  abort_ = false;
  playing_ = true;
  bool failed = false, aborted = false;
  uint32_t remaining = w.dataBytes & ~1u;

  while (remaining > 0) {
    if (abort_) {
      aborted = true;
      break;
    }
    const size_t want = remaining < kChunkBytes ? remaining : kChunkBytes;
    size_t got = f.read(reinterpret_cast<uint8_t*>(buf_), want);
    if (got < sizeof(int16_t)) {
      log_w("speaker: %s short read with %u bytes left", path, (unsigned)remaining);
      failed = true;
      break;
    }
    got &= ~(size_t)1;
    const size_t n = got / sizeof(int16_t);

    // Volume: 8.8 fixed point, read once per chunk (the brain may change it at any time).
    int32_t gain = (int32_t)(volume_ * (float)kGainOne + 0.5f);
    if (gain < 0) gain = 0;
    if (gain > kGainOne) gain = kGainOne;
    if (gain == 0) {
      memset(buf_, 0, got);
    } else if (gain != kGainOne) {
      for (size_t i = 0; i < n; ++i) {
        int32_t v = ((int32_t)buf_[i] * gain) >> 8;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        buf_[i] = (int16_t)v;
      }
    }

    if (i2s.write(reinterpret_cast<const uint8_t*>(buf_), got) != got) {
      log_w("speaker: I2S write failed (%d)", i2s.lastError());
      failed = true;
      break;
    }
    remaining -= got;
  }
  f.close();

  // A completed file gets a silent tail so the amp settles on zero. An aborted one does not:
  // whatever interrupted it wants the speaker back right now.
  if (!failed && !aborted) writeSilence(kTailMs);
  playing_ = false;
  return !failed;
}

}  // namespace troll
