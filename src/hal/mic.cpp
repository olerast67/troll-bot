// Troll Bot — MAX4466 electret mic on ADC1. Sampled in short bursts every 10 ms; we only
// need an envelope: claps (sharp spike then quiet), shouting (sustained loud), talking.
#include "mic.h"

namespace troll {

namespace {
constexpr float    ENV_ATTACK        = 0.5f;    // EMA weight when the burst is louder than the envelope
constexpr float    ENV_RELEASE       = 0.1f;    // ...and when it is quieter (tau ≈ 100 ms)
constexpr uint32_t CLAP_WINDOW_MS    = 150;     // the spike must be over within this
constexpr uint32_t CLAP_REFRACTORY_MS = 400;
constexpr uint32_t LOUD_HOLD_MS      = 300;
constexpr uint32_t TALK_HOLD_MS      = 700;
constexpr uint32_t TALK_RELEASE_MS   = 500;     // pauses between words must not end "talking"
constexpr uint16_t QUIET_ENV         = MIC_LOUD_THRESHOLD / 2;   // a clap must come out of this
constexpr uint16_t LOUD_RELEASE      = (uint16_t)(MIC_LOUD_THRESHOLD * 7 / 10);
}  // namespace

void Mic::begin() {
  analogReadResolution(12);
  analogRead(PIN_MIC);                        // attach the pin
  analogSetPinAttenuation(PIN_MIC, ADC_11db);
  env_ = peak_ = prevEnv_ = 0;
  loud_ = talking_ = clap_ = false;
  silent_ = true;
  loudSince_ = talkSince_ = silentSince_ = lastSpike_ = lastClapAt_ = 0;
  log_i("mic: ready on GPIO %u (clap %u, loud %u, talk %u)", PIN_MIC, MIC_CLAP_THRESHOLD, MIC_LOUD_THRESHOLD,
        MIC_TALK_THRESHOLD);
}

void Mic::update(uint32_t now) {
  // One burst: peak-to-peak of MIC_BURST_SAMPLES back-to-back reads (~1 ms).
  uint16_t mn = 4095, mx = 0;
  for (uint8_t k = 0; k < MIC_BURST_SAMPLES; k++) {
    const uint16_t v = analogRead(PIN_MIC);
    if (v < mn) mn = v;
    if (v > mx) mx = v;
  }
  peak_    = mx > mn ? (uint16_t)(mx - mn) : 0;
  prevEnv_ = env_;
  const float k = peak_ > env_ ? ENV_ATTACK : ENV_RELEASE;
  env_ = (uint16_t)((float)env_ + ((float)peak_ - (float)env_) * k);

  // ---- clap: a spike out of quiet that is gone within CLAP_WINDOW_MS
  if (lastSpike_ == 0) {
    if (peak_ >= MIC_CLAP_THRESHOLD && prevEnv_ < QUIET_ENV && (lastClapAt_ == 0 || now - lastClapAt_ >= CLAP_REFRACTORY_MS)) {
      lastSpike_ = now ? now : 1;
    }
  } else {
    const uint32_t age = now - lastSpike_;
    if (peak_ < MIC_TALK_THRESHOLD) {
      if (age <= CLAP_WINDOW_MS) {
        clap_      = true;
        lastClapAt_ = now ? now : 1;
      }
      lastSpike_ = 0;          // either a clap or a spike that faded too late
    } else if (age > CLAP_WINDOW_MS) {
      lastSpike_ = 0;          // still loud: shouting / music, not a clap
    }
  }

  // ---- loud (shouting): sustained envelope, with release hysteresis
  if (env_ > MIC_LOUD_THRESHOLD) {
    if (loudSince_ == 0) loudSince_ = now ? now : 1;
    if (!loud_ && now - loudSince_ >= LOUD_HOLD_MS) loud_ = true;
  } else if (env_ < LOUD_RELEASE || !loud_) {
    loudSince_ = 0;
    loud_      = false;
  }

  // ---- talking / silence. Speech has gaps between words: the talk timer survives a gap
  // shorter than TALK_RELEASE_MS, so "talking" = above the talk level for TALK_HOLD_MS with no
  // long pause; "silent" = below it for MIC_QUIET_MS.
  if (env_ > MIC_TALK_THRESHOLD) {
    if (talkSince_ == 0) talkSince_ = now ? now : 1;
    if (!talking_ && now - talkSince_ >= TALK_HOLD_MS) talking_ = true;
    silentSince_ = 0;
    silent_      = false;
  } else {
    if (silentSince_ == 0) silentSince_ = now ? now : 1;
    const uint32_t quiet = now - silentSince_;
    if (quiet >= TALK_RELEASE_MS) {
      talking_   = false;
      talkSince_ = 0;
    }
    if (!silent_ && quiet >= MIC_QUIET_MS) silent_ = true;
  }
}

void Mic::mute(uint32_t now) {
  env_ = peak_ = prevEnv_ = 0;
  loud_ = talking_ = clap_ = false;
  loudSince_ = talkSince_ = lastSpike_ = 0;
  lastClapAt_ = now ? now : 1;          // the tail of our own sound is not a clap either
  if (!silent_) silentSince_ = 0;       // the quiet period starts over once we shut up
}

bool Mic::takeClap() {
  const bool c = clap_;
  clap_ = false;
  return c;
}

}  // namespace troll
