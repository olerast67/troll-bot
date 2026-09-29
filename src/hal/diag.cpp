// Troll Bot — Diag: a byte ring between the tasks that produce tagged log lines and the
// console task that writes them to the USB serial port. See diag.h.
//
// Threading: put() and drain() copy at most kLongLine bytes inside a critical section, no I/O
// and no allocation in there.
#include "diag.h"
#include <string.h>

namespace troll {

Diag diag;

namespace {
constexpr size_t   kRingBytes = DIAG_RING_BYTES;
constexpr uint32_t kRetryMs   = 5;
}  // namespace

void Diag::begin() {
  if (buf_ != nullptr) return;
  buf_ = static_cast<char*>(malloc(kRingBytes));
  if (buf_ == nullptr) {
    log_e("diag: ring allocation failed, tagged log lines are lost");
    return;
  }
  cap_ = kRingBytes;
  head_ = count_ = 0;
}

bool Diag::put(const char* text, size_t len) {
  if (buf_ == nullptr || text == nullptr || len == 0) return false;
  if (len > kLongLine) len = kLongLine;
  bool ok = false;
  portENTER_CRITICAL(&mux_);
  if (cap_ - count_ >= len + 1) {
    size_t w = (head_ + count_) % cap_;
    const size_t first = (cap_ - w) < len ? (cap_ - w) : len;
    memcpy(buf_ + w, text, first);
    if (first < len) memcpy(buf_, text + first, len - first);
    w = (w + len) % cap_;
    buf_[w] = '\n';
    count_ += len + 1;
    ok = true;
  } else {
    dropped_ = dropped_ + 1;
  }
  portEXIT_CRITICAL(&mux_);
  return ok;
}

bool Diag::line(const char* text) {
  return text != nullptr && put(text, strlen(text));
}

bool Diag::printf(const char* fmt, ...) {
  char tmp[kShortLine];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  if (n <= 0) return false;
  if ((size_t)n >= sizeof(tmp)) n = (int)sizeof(tmp) - 1;
  return put(tmp, (size_t)n);
}

bool Diag::printfLong(uint32_t waitMs, const char* fmt, ...) {
  char tmp[kLongLine];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  if (n <= 0) return false;
  if ((size_t)n >= sizeof(tmp)) n = (int)sizeof(tmp) - 1;
  const uint32_t t0 = millis();
  for (;;) {
    bool room = false;
    portENTER_CRITICAL(&mux_);
    room = buf_ != nullptr && cap_ - count_ >= (size_t)n + 1;
    portEXIT_CRITICAL(&mux_);
    if (room || millis() - t0 >= waitMs) break;
    vTaskDelay(pdMS_TO_TICKS(kRetryMs));
  }
  return put(tmp, (size_t)n);
}

size_t Diag::drain(char* out, size_t cap) {
  if (buf_ == nullptr || out == nullptr || cap == 0) return 0;
  size_t n = 0;
  portENTER_CRITICAL(&mux_);
  n = count_ < cap ? count_ : cap;
  if (n > 0) {
    const size_t first = (cap_ - head_) < n ? (cap_ - head_) : n;
    memcpy(out, buf_ + head_, first);
    if (first < n) memcpy(out + first, buf_, n - first);
    head_ = (head_ + n) % cap_;
    count_ -= n;
  }
  portEXIT_CRITICAL(&mux_);
  return n;
}

void Diag::brainSink(const char* line) {
  if (line == nullptr) return;
  if (!diag.events() && strncmp(line, "[EV]", 4) == 0) return;
  diag.line(line);
}

}  // namespace troll
