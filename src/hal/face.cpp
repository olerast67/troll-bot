// Troll Bot — Face: procedural eyes on the 128x128 display. Implements IFace (see face.h).
//
// Threading: the brain task only writes small request fields under mux_. The face task
// (CORE_REALTIME, FACE_FPS) copies them at the start of every frame, advances the easing,
// draws into a sprite in PSRAM and pushes it to the panel. No heap use after begin().
#include "face.h"
#include "display_config.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_random.h>
#include <math.h>
#include <string.h>

namespace troll {

namespace {

// ---------------------------------------------------------------- geometry (pixels)
constexpr int EYE_W       = 40;    // eye size at rest (ARCHITECTURE 6.9)
constexpr int EYE_H       = 44;
constexpr int EYE_CY      = 52;    // eye centre row
constexpr int EYE_L_CX    = 36;    // screen-left eye (the robot's right eye)
constexpr int EYE_R_CX    = 92;    // screen-right eye
constexpr int MOUTH_CX    = 64;
constexpr int MOUTH_CY    = 96;    // reference row for the mouth shapes
constexpr int LOOK_MARGIN = 3;     // the pupil never touches the eye border
constexpr int CAPTION_PAD = 2;

// lookAt() x is in the robot's frame (+1 = the robot looks to ITS right). The screen faces
// the owner, so the robot's right is the viewer's left: pupils move towards smaller x.
// Flip the sign here if the display is mounted mirrored.
constexpr float LOOK_X_SIGN = -1.0f;

// ---------------------------------------------------------------- timing (ms)
constexpr uint32_t BLINK_CLOSE_MS = 60;
constexpr uint32_t BLINK_OPEN_MS  = 60;
constexpr uint32_t BLINK_MIN_MS   = 2000, BLINK_MAX_MS  = 6000;
constexpr uint32_t GLANCE_MIN_MS  = 4000, GLANCE_MAX_MS = 9000;
constexpr uint32_t GLANCE_OUT_MS  = 200,  GLANCE_HOLD_MS = 400, GLANCE_BACK_MS = 300;
constexpr uint32_t SCHEME_MIN_MS  = 1200, SCHEME_MAX_MS = 3000;   // Scheming quick glances
constexpr uint32_t SCHEME_OUT_MS  = 90,   SCHEME_HOLD_MS = 220,  SCHEME_BACK_MS = 140;
constexpr float    BREATH_PERIOD_MS = 3800.0f;
constexpr float    TWO_PI_F = 6.2831853f;
constexpr float    DEG2RAD  = 0.017453293f;

// ---------------------------------------------------------------- colours
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
constexpr uint16_t COL_BG          = 0x0000;
constexpr uint16_t COL_PUPIL       = 0x0000;
constexpr uint16_t COL_WHITE       = 0xFFFF;
constexpr uint16_t COL_BROW        = rgb565(96, 96, 112);
constexpr uint16_t COL_TONGUE      = rgb565(255, 96, 140);
constexpr uint16_t COL_TONGUE_LINE = rgb565(200, 40, 90);
constexpr uint16_t COL_TEXT        = rgb565(235, 235, 240);
constexpr uint16_t COL_TEST_RED    = rgb565(255, 0, 0);
constexpr uint16_t COL_TEST_GREEN  = rgb565(0, 255, 0);
constexpr uint16_t COL_TEST_BLUE   = rgb565(0, 0, 255);
constexpr uint16_t COL_TEST_YELLOW = rgb565(255, 255, 0);
constexpr int      TEST_CORNER     = 30;
constexpr uint16_t COL_HAT         = rgb565(210, 30, 40);
constexpr uint16_t COL_HAT_TRIM    = rgb565(245, 245, 245);
constexpr int      HAT_BAND_Y      = 20;    // bottom of the white trim; the eyes start at row 30
constexpr int      HAT_BAND_H      = 7;
constexpr int      HAT_X0          = 18, HAT_X1 = 110;   // trim from..to
constexpr int      HAT_TIP_X       = 96, HAT_TIP_Y = 1;  // the tip leans to the viewer's right
constexpr int      HAT_POMPOM_R    = 4;
constexpr int      BIG_TEXT_SIZE   = 5;     // 10 px font × 5 = 50 px digits

// Eye palette (rgb888 components, eased like every other eye parameter).
constexpr float EYE_R = 120, EYE_G = 230, EYE_B = 255;    // cyan-white
constexpr float HOT_R = 255, HOT_G = 90,  HOT_B = 40;     // Angry / Evil
constexpr float DEAD_R = 110, DEAD_G = 110, DEAD_B = 110; // Dead
constexpr float SAD_R = 100, SAD_G = 190, SAD_B = 255;    // Sad: a touch bluer

// ---------------------------------------------------------------- small helpers
inline float easeInOut(float t) {
  if (t <= 0.f) return 0.f;
  if (t >= 1.f) return 1.f;
  if (t < 0.5f) return 4.f * t * t * t;
  const float u = -2.f * t + 2.f;
  return 1.f - u * u * u * 0.5f;
}
inline float lerp(float a, float b, float s) { return a + (b - a) * s; }
inline float rnd01() { return (float)(esp_random() >> 8) * (1.0f / 16777216.0f); }
inline float rndBetween(float lo, float hi) { return lo + rnd01() * (hi - lo); }
inline uint32_t rndMs(uint32_t lo, uint32_t hi) { return lo + (esp_random() % (hi - lo + 1)); }
inline int roundi(float v) { return (int)lroundf(v); }
inline bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

inline LGFX* G(void* p) { return static_cast<LGFX*>(p); }
inline lgfx::LGFX_Sprite* S(void* p) { return static_cast<lgfx::LGFX_Sprite*>(p); }

// Expressions that own the look direction: no idle glances on top of them.
inline bool ownsLook(Expression e) {
  return e == Expression::Scheming || e == Expression::Suspicious || e == Expression::Offended;
}
// Expressions whose lids are scripted: no blinking, no glances.
inline bool noBlink(Expression e) {
  return e == Expression::Dead || e == Expression::Asleep || e == Expression::Dizzy;
}

// Drops an incomplete UTF-8 sequence left at the end of a truncated string.
void trimUtf8(char* s) {
  const size_t n = strlen(s);
  if (n == 0) return;
  size_t i = n;
  while (i > 0 && (((uint8_t)s[i - 1]) & 0xC0) == 0x80) i--;   // back to the lead byte
  if (i == 0) { s[0] = 0; return; }
  const uint8_t lead = (uint8_t)s[i - 1];
  size_t need = 1;
  if ((lead & 0xE0) == 0xC0) need = 2;
  else if ((lead & 0xF0) == 0xE0) need = 3;
  else if ((lead & 0xF8) == 0xF0) need = 4;
  if (n - (i - 1) < need) s[i - 1] = 0;
}

}  // namespace

// ================================================================ lifecycle

bool Face::begin() {
  if (gfx_) return true;

  LGFX* gfx = new LGFX();
  if (!gfx->init()) {
    log_e("face: display init failed");
    delete gfx;
    return false;
  }
  gfx->setRotation(TFT_ROTATION);
  gfx->fillScreen(COL_BG);

  lgfx::LGFX_Sprite* spr = new lgfx::LGFX_Sprite(gfx);
  spr->setColorDepth(16);
  spr->setPsram(true);
  bool inPsram = true;
  if (!spr->createSprite(TFT_W, TFT_H)) {
    log_w("face: sprite does not fit in PSRAM, trying internal RAM");
    spr->setPsram(false);
    inPsram = false;
    if (!spr->createSprite(TFT_W, TFT_H)) {
      log_e("face: sprite allocation failed, the face stays black");
      delete spr;
      gfx_ = gfx;
      return false;
    }
  }
  spr->fillScreen(COL_BG);

  const uint32_t now = millis();
  targetsFor(Expression::Asleep, curL_, curR_);
  fromL_ = toL_ = curL_;
  fromR_ = toR_ = curR_;
  drawExpr_ = Expression::Asleep;
  transProgress_ = 1.f;
  nextBlinkAt_  = now + rndMs(BLINK_MIN_MS, BLINK_MAX_MS);
  nextGlanceAt_ = now + rndMs(GLANCE_MIN_MS, GLANCE_MAX_MS);

  gfx_ = gfx;
  sprite_ = spr;
  log_i("face: %dx%d ready, sprite in %s", TFT_W, TFT_H, inPsram ? "PSRAM" : "internal RAM");
  return true;
}

void Face::startTask() {
  if (task_) return;
  xTaskCreatePinnedToCore(taskEntry, "face", TASK_FACE_STACK, this, TASK_PRIO_FACE, &task_,
                          CORE_REALTIME);
}

void Face::taskEntry(void* self) { static_cast<Face*>(self)->loop(); }

void Face::loop() {
  const TickType_t period = pdMS_TO_TICKS(1000 / FACE_FPS);
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    renderFrame(millis());
    vTaskDelayUntil(&last, period);
  }
}

// ================================================================ IFace (brain task)

void Face::setExpression(Expression e, uint16_t transitionMs) {
  if (e >= Expression::_Count) e = Expression::Neutral;
  portENTER_CRITICAL(&mux_);
  expr_ = e;
  pendingExpr_ = e;
  pendingTransMs_ = transitionMs;
  exprSeq_++;
  portEXIT_CRITICAL(&mux_);
}

void Face::lookAt(float x, float y, uint16_t ms) {
  x = clampf(x, -1.f, 1.f);
  y = clampf(y, -1.f, 1.f);
  portENTER_CRITICAL(&mux_);
  lookReqX_ = x;
  lookReqY_ = y;
  lookReqMs_ = ms;
  lookDirty_ = true;
  portEXIT_CRITICAL(&mux_);
}

void Face::blink() {
  const uint32_t at = millis() | 1u;   // never 0: 0 means "no request pending"
  portENTER_CRITICAL(&mux_);
  blinkAt_ = at;
  portEXIT_CRITICAL(&mux_);
}

void Face::setScreen(bool on) {
  portENTER_CRITICAL(&mux_);
  screenOn_ = on;
  portEXIT_CRITICAL(&mux_);
}

void Face::flash(uint16_t ms) {
  const uint32_t until = millis() + ms;
  portENTER_CRITICAL(&mux_);
  flashUntil_ = until;
  portEXIT_CRITICAL(&mux_);
}

void Face::showText(const char* utf8, uint16_t ms) {
  char buf[sizeof(text_)] = {0};
  if (utf8) {
    strncpy(buf, utf8, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    trimUtf8(buf);
  }
  const uint32_t until = millis() + ms;
  portENTER_CRITICAL(&mux_);
  memcpy(text_, buf, sizeof(text_));
  textUntil_ = until;
  textSeq_++;
  portEXIT_CRITICAL(&mux_);
}

void Face::setIdle(bool on) {
  portENTER_CRITICAL(&mux_);
  idle_ = on;
  portEXIT_CRITICAL(&mux_);
}

void Face::setHat(bool on) {
  portENTER_CRITICAL(&mux_);
  hat_ = on;
  portEXIT_CRITICAL(&mux_);
}

void Face::testPattern(uint16_t ms) {
  const uint32_t until = millis() + ms;
  portENTER_CRITICAL(&mux_);
  testUntil_ = until;
  testOn_ = ms != 0;
  portEXIT_CRITICAL(&mux_);
}

// ================================================================ frame (face task)

void Face::renderFrame(uint32_t now) {
  if (!sprite_ || !gfx_) return;
  frameNow_ = now;

  // ---- 1. copy the brain's requests (tiny critical section, no I/O inside)
  uint8_t    exprSeq;
  Expression exprReq;
  uint16_t   exprMs;
  bool       lookDirty;
  float      lookReqX, lookReqY;
  uint16_t   lookReqMs;
  uint32_t   blinkReq, flashUntil, textUntil;
  bool       screenOn, idle, testOn, hat;
  uint8_t    textSeq;
  portENTER_CRITICAL(&mux_);
  hat = hat_;
  if (testOn_ && due(now, testUntil_)) testOn_ = false;
  testOn = testOn_;
  exprSeq = exprSeq_;
  exprReq = pendingExpr_;
  exprMs = pendingTransMs_;
  lookDirty = lookDirty_;
  lookDirty_ = false;
  lookReqX = lookReqX_;
  lookReqY = lookReqY_;
  lookReqMs = lookReqMs_;
  blinkReq = blinkAt_;
  blinkAt_ = 0;
  flashUntil = flashUntil_;
  textUntil = textUntil_;
  screenOn = screenOn_;
  idle = idle_;
  textSeq = textSeq_;
  if (textSeq != textSeqSeen_) memcpy(caption_, text_, sizeof(caption_));
  portEXIT_CRITICAL(&mux_);

  // ---- 2. apply them
  if (exprSeq != exprSeqSeen_) {
    exprSeqSeen_ = exprSeq;
    beginTransition(exprReq, exprMs, now);
  }
  if (lookDirty) {
    lookFromX_ = lookX_;
    lookFromY_ = lookY_;
    lookToX_ = lookReqX;
    lookToY_ = lookReqY;
    lookStart_ = now;
    lookMs_ = lookReqMs;
  }
  if (textSeq != textSeqSeen_) {
    textSeqSeen_ = textSeq;
    caption_[sizeof(caption_) - 1] = 0;
    layoutCaption();
  }
  if (blinkReq != 0 && blinkStart_ == 0 && !noBlink(drawExpr_)) blinkStart_ = now;

  // ---- 3. advance the animation
  ease(now);
  updateBlink(now, idle);
  updateGlance(now, idle);

  lgfx::LGFX_Sprite* spr = S(sprite_);
  LGFX* gfx = G(gfx_);

  // ---- 4. draw
  if (testOn) {
    drawTestPattern();                          // self-test: the panel itself is what is looked at
  } else if (!due(now, flashUntil)) {
    spr->fillScreen(COL_WHITE);                 // scream flash wins over everything
  } else if (!screenOn) {
    spr->fillScreen(COL_BG);                    // "dead" / "sleep": pitch black every frame
  } else {
    spr->fillScreen(COL_BG);

    EyeParams l = curL_, r = curR_;

    // brain look + glance overlay, in the robot's frame
    const float gx = lookX_ + glanceX_, gy = lookY_ + glanceY_;
    l.lookX += gx; l.lookY += gy;
    r.lookX += gx; r.lookY += gy;

    // blink: lids come down from the top, brows dip a little
    const float blinkT = blinkPhase(now);
    if (blinkT > 0.f) {
      if (l.lidTop < blinkT) l.lidTop = blinkT;
      if (r.lidTop < blinkT) r.lidTop = blinkT;
      l.browHeight -= 0.25f * blinkT;
      r.browHeight -= 0.25f * blinkT;
    }

    // Asleep: the closed lids breathe
    if (l.breath > 0.001f) {
      const float b = 0.5f + 0.5f * sinf((float)now * (TWO_PI_F / BREATH_PERIOD_MS));
      l.open += l.breath * 0.04f * b;
      r.open += r.breath * 0.04f * b;
    }
    // Sleepy: lids drift, fighting sleep
    if (drawExpr_ == Expression::Sleepy) {
      const float d = 0.05f * sinf((float)now * 0.0015f) * transProgress_;
      l.lidTop += d;
      r.lidTop += d;
    }

    // whole-face motion: Scared jitter, Dizzy bobbing, idle breathing
    int jx = 0, jy = 0;
    if (l.shake > 0.001f) {
      jx = roundi(l.shake * rndBetween(-2.f, 2.f));
      jy = roundi(l.shake * rndBetween(-2.f, 2.f));
    }
    int bobL = 0, bobR = 0;
    if (roundi(l.special) == 2) {
      bobL = roundi(3.f * sinf((float)now * 0.006f));
      bobR = -bobL;
    } else if (idle && !noBlink(drawExpr_)) {
      bobL = bobR = roundi(sinf((float)now * (TWO_PI_F / 4200.f)));
    }

    drawEye(l, EYE_L_CX + jx, EYE_CY + jy + bobL, true);
    drawEye(r, EYE_R_CX + jx, EYE_CY + jy + bobR, false);
    drawMouth(drawExpr_);
    if (hat) drawHat();
    if (!due(now, textUntil) && caption_[0]) {
      if (captionBig_) drawBigCaption();
      else drawCaption();
    }
  }

  // ---- 5. push (DMA when the bus allows it)
  gfx->startWrite();
  spr->pushSprite(0, 0);
  gfx->endWrite();
}

void Face::beginTransition(Expression e, uint16_t ms, uint32_t now) {
  const Expression prev = drawExpr_;
  if (e == Expression::Suspicious) suspiciousRight_ = !suspiciousRight_;
  fromL_ = curL_;
  fromR_ = curR_;
  targetsFor(e, toL_, toR_);
  transStart_ = now;
  transMs_ = ms;
  drawExpr_ = e;
  if (ms == 0) {
    curL_ = toL_;
    curR_ = toR_;
  }
  if (noBlink(e)) blinkStart_ = 0;   // the lids are scripted now, cancel a running blink
  if (e == Expression::Scheming && prev != Expression::Scheming) {
    nextGlanceAt_ = now + rndMs(600, 1500);
  } else if (e != Expression::Scheming && prev == Expression::Scheming) {
    nextGlanceAt_ = now + rndMs(GLANCE_MIN_MS, GLANCE_MAX_MS);
  }
}

void Face::ease(uint32_t now) {
  float s = 1.f;
  if (transMs_ > 0) {
    const uint32_t dt = now - transStart_;
    s = dt >= transMs_ ? 1.f : easeInOut((float)dt / (float)transMs_);
  }
  transProgress_ = s;
  lerpParams(fromL_, toL_, s, curL_);
  lerpParams(fromR_, toR_, s, curR_);

  float sl = 1.f;
  if (lookMs_ > 0) {
    const uint32_t dt = now - lookStart_;
    sl = dt >= lookMs_ ? 1.f : easeInOut((float)dt / (float)lookMs_);
  }
  lookX_ = lerp(lookFromX_, lookToX_, sl);
  lookY_ = lerp(lookFromY_, lookToY_, sl);
}

void Face::lerpParams(const EyeParams& a, const EyeParams& b, float s, EyeParams& o) {
  o.open       = lerp(a.open, b.open, s);
  o.width      = lerp(a.width, b.width, s);
  o.browAngle  = lerp(a.browAngle, b.browAngle, s);
  o.browHeight = lerp(a.browHeight, b.browHeight, s);
  o.pupil      = lerp(a.pupil, b.pupil, s);
  o.lookX      = lerp(a.lookX, b.lookX, s);
  o.lookY      = lerp(a.lookY, b.lookY, s);
  o.lidTop     = lerp(a.lidTop, b.lidTop, s);
  o.lidBottom  = lerp(a.lidBottom, b.lidBottom, s);
  o.round      = lerp(a.round, b.round, s);
  o.shake      = lerp(a.shake, b.shake, s);
  o.breath     = lerp(a.breath, b.breath, s);
  o.colR       = lerp(a.colR, b.colR, s);
  o.colG       = lerp(a.colG, b.colG, s);
  o.colB       = lerp(a.colB, b.colB, s);
  o.special    = s < 0.5f ? a.special : b.special;   // a half-drawn X makes no sense
}

// ---------------------------------------------------------------- blink

void Face::updateBlink(uint32_t now, bool idle) {
  if (blinkStart_ != 0) {
    if (now - blinkStart_ >= BLINK_CLOSE_MS + BLINK_OPEN_MS) {
      blinkStart_ = 0;
      nextBlinkAt_ = now + rndMs(BLINK_MIN_MS, BLINK_MAX_MS);
    }
    return;
  }
  // Auto blinks only while idle (setIdle(false) = the brain wants a stare); blink() still works.
  if (!due(now, nextBlinkAt_)) return;
  if (idle && !noBlink(drawExpr_)) blinkStart_ = now;
  else nextBlinkAt_ = now + rndMs(BLINK_MIN_MS, BLINK_MAX_MS);
}

float Face::blinkPhase(uint32_t now) const {
  if (blinkStart_ == 0) return 0.f;
  const uint32_t dt = now - blinkStart_;
  if (dt < BLINK_CLOSE_MS) return easeInOut((float)dt / (float)BLINK_CLOSE_MS);
  const uint32_t dt2 = dt - BLINK_CLOSE_MS;
  if (dt2 < BLINK_OPEN_MS) return 1.f - easeInOut((float)dt2 / (float)BLINK_OPEN_MS);
  return 0.f;
}

// ---------------------------------------------------------------- glances

void Face::updateGlance(uint32_t now, bool idle) {
  if (glanceActive_) {
    const uint32_t dt = now - glanceStart_;
    float k;
    if (dt < glanceOutMs_) {
      k = easeInOut((float)dt / (float)glanceOutMs_);
    } else if (dt < glanceOutMs_ + glanceHoldMs_) {
      k = 1.f;
    } else if (dt < glanceOutMs_ + glanceHoldMs_ + glanceBackMs_) {
      k = 1.f - easeInOut((float)(dt - glanceOutMs_ - glanceHoldMs_) / (float)glanceBackMs_);
    } else {
      k = 0.f;
      glanceActive_ = false;
      nextGlanceAt_ = now + (drawExpr_ == Expression::Scheming ? rndMs(SCHEME_MIN_MS, SCHEME_MAX_MS)
                                                                : rndMs(GLANCE_MIN_MS, GLANCE_MAX_MS));
    }
    glanceX_ = glanceAmpX_ * k;
    glanceY_ = glanceAmpY_ * k;
    return;
  }
  glanceX_ = glanceY_ = 0.f;
  if (!due(now, nextGlanceAt_)) return;

  if (drawExpr_ == Expression::Scheming) {
    // Quick shifty dart: mostly back towards the centre / away from the owner, then back.
    glanceAmpX_ = rndBetween(0.35f, 0.7f) * (rnd01() < 0.7f ? -1.f : 1.f);
    glanceAmpY_ = rndBetween(-0.2f, 0.2f);
    glanceOutMs_ = SCHEME_OUT_MS;
    glanceHoldMs_ = SCHEME_HOLD_MS;
    glanceBackMs_ = SCHEME_BACK_MS;
    glanceActive_ = true;
    glanceStart_ = now;
    return;
  }
  if (!idle || ownsLook(drawExpr_) || noBlink(drawExpr_)) {
    nextGlanceAt_ = now + rndMs(GLANCE_MIN_MS, GLANCE_MAX_MS);
    return;
  }
  glanceAmpX_ = rndBetween(-0.5f, 0.5f);
  glanceAmpY_ = rndBetween(-0.3f, 0.3f);
  glanceOutMs_ = GLANCE_OUT_MS;
  glanceHoldMs_ = GLANCE_HOLD_MS;
  glanceBackMs_ = GLANCE_BACK_MS;
  glanceActive_ = true;
  glanceStart_ = now;
}

// ================================================================ expressions

void Face::targetsFor(Expression e, EyeParams& l, EyeParams& r) const {
  EyeParams p;   // defaults are Neutral: round-ish open eyes, flat brows, medium pupils
  p.colR = EYE_R; p.colG = EYE_G; p.colB = EYE_B;

  switch (e) {
    case Expression::Sleepy:      // half lids, looking a bit down
      p.lidTop = 0.5f; p.browHeight = -0.25f; p.lookY = 0.25f; p.pupil = 0.55f;
      break;
    case Expression::Asleep:      // closed, slow breathing
      p.open = 0.04f; p.breath = 1.f; p.browHeight = -0.3f; p.pupil = 0.f; p.round = 0.5f;
      break;
    case Expression::Bored:       // flat lids, looking sideways
      p.lidTop = 0.45f; p.browHeight = -0.15f; p.lookX = 0.6f; p.lookY = 0.05f;
      p.pupil = 0.45f; p.round = 0.3f;
      break;
    case Expression::Smug:        // narrow, one brow up, bottom lids up (asymmetry below)
      p.open = 0.75f; p.lidTop = 0.2f; p.lidBottom = 0.35f; p.pupil = 0.45f;
      p.lookX = 0.25f; p.round = 0.35f;
      break;
    case Expression::Scheming:    // narrowed, brows down, eyes towards the owner + quick darts
      p.open = 0.55f; p.lidTop = 0.3f; p.browAngle = 0.6f; p.browHeight = -0.25f;
      p.lookX = 0.6f; p.pupil = 0.4f; p.round = 0.3f;
      break;
    case Expression::Evil:        // wide eyes, brows slammed down, grin, red-orange
      p.open = 1.15f; p.width = 1.05f; p.browAngle = 0.9f; p.browHeight = -0.45f;
      p.pupil = 0.35f; p.lidTop = 0.08f; p.round = 0.35f;
      p.colR = HOT_R; p.colG = HOT_G; p.colB = HOT_B;
      break;
    case Expression::Angry:       // narrowed, brows down hard, red-orange
      p.open = 0.8f; p.lidTop = 0.25f; p.browAngle = 1.f; p.browHeight = -0.6f;
      p.pupil = 0.35f; p.round = 0.3f;
      p.colR = HOT_R; p.colG = HOT_G; p.colB = HOT_B;
      break;
    case Expression::Offended:    // brows raised, demonstratively looking away
      p.open = 0.9f; p.lidTop = 0.15f; p.lidBottom = 0.1f; p.browHeight = 0.6f;
      p.browAngle = -0.2f; p.lookX = -0.8f; p.lookY = -0.3f; p.pupil = 0.45f;
      break;
    case Expression::Innocent:    // huge round eyes, big pupils, brows up
      p.open = 1.25f; p.width = 1.2f; p.pupil = 0.85f; p.browHeight = 0.5f;
      p.browAngle = -0.3f; p.lookY = -0.1f; p.round = 0.5f;
      break;
    case Expression::Surprised:   // big eyes, tiny pupils, brows way up
      p.open = 1.2f; p.width = 1.05f; p.pupil = 0.3f; p.browHeight = 0.85f; p.round = 0.5f;
      break;
    case Expression::Scared:      // big eyes, tiny pupils, sad brows, shaking
      p.open = 1.15f; p.pupil = 0.3f; p.browAngle = -0.7f; p.browHeight = 0.5f;
      p.shake = 1.f; p.round = 0.5f;
      break;
    case Expression::Dizzy:       // spirals
      p.special = 2.f; p.browHeight = 0.2f; p.browAngle = -0.2f; p.round = 0.5f;
      break;
    case Expression::Dead:        // X X, grey
      p.special = 1.f; p.browAngle = 0.15f; p.browHeight = 0.1f; p.pupil = 0.f;
      p.colR = DEAD_R; p.colG = DEAD_G; p.colB = DEAD_B;
      break;
    case Expression::Sad:         // sad brows, drooping lids, looking down, frown
      p.open = 0.85f; p.browAngle = -0.8f; p.browHeight = 0.3f; p.lidTop = 0.35f;
      p.lookY = 0.5f; p.pupil = 0.5f;
      p.colR = SAD_R; p.colG = SAD_G; p.colB = SAD_B;
      break;
    case Expression::Suspicious:  // side-eye through narrow lids, alternating side
      p.open = 0.5f; p.lidTop = 0.3f; p.lidBottom = 0.1f;
      p.lookX = suspiciousRight_ ? 0.9f : -0.9f; p.browAngle = 0.4f; p.pupil = 0.4f;
      p.round = 0.3f;
      break;
    case Expression::Mocking:     // one eye rolled up, tongue out (asymmetry below)
      p.lookX = 0.3f; p.lookY = -0.4f; p.pupil = 0.5f; p.round = 0.45f;
      break;
    case Expression::Pleased:     // happy arcs: bottom lids high, small smile
      p.open = 0.9f; p.lidBottom = 0.55f; p.browHeight = 0.2f; p.browAngle = -0.1f;
      p.round = 0.5f;
      break;
    case Expression::Neutral:
    case Expression::_Count:
    default:
      break;
  }

  l = p;
  r = p;

  // asymmetric touches (l = screen-left eye)
  switch (e) {
    case Expression::Smug:
      l.browHeight = 0.6f;  l.browAngle = 0.35f;
      r.browHeight = -0.15f; r.browAngle = 0.15f;
      break;
    case Expression::Suspicious:
      l.browHeight = 0.3f;
      r.browHeight = -0.2f;
      break;
    case Expression::Mocking:
      l.special = 3.f; l.browHeight = 0.4f; l.browAngle = -0.1f;
      r.browHeight = -0.2f; r.browAngle = 0.2f;
      break;
    default:
      break;
  }
}

// ================================================================ drawing

void Face::drawEye(const EyeParams& p, int cx, int cy, bool leftEye) {
  lgfx::LGFX_Sprite* s = S(sprite_);
  const uint16_t col = rgb565((uint8_t)clampf(p.colR, 0.f, 255.f), (uint8_t)clampf(p.colG, 0.f, 255.f),
                              (uint8_t)clampf(p.colB, 0.f, 255.f));

  int w = roundi(EYE_W * clampf(p.width, 0.5f, 1.4f));
  int h = roundi(EYE_H * clampf(p.open, 0.03f, 1.35f));
  if (w < 6) w = 6;
  if (h < 2) h = 2;
  const int x0 = cx - w / 2, y0 = cy - h / 2;
  const int minDim = w < h ? w : h;
  int rad = roundi(minDim * clampf(p.round, 0.f, 0.5f));
  if (rad > minDim / 2) rad = minDim / 2;
  const int special = roundi(p.special);

  if (special == 1) {
    // Dead: two thick strokes, no eye body
    const int m = 5;
    s->drawWideLine(x0 + m, y0 + m, x0 + w - m, y0 + h - m, 3.f, col);
    s->drawWideLine(x0 + w - m, y0 + m, x0 + m, y0 + h - m, 3.f, col);
  } else {
    s->fillRoundRect(x0, y0, w, h, rad, col);
    s->setClipRect(x0, y0, w, h);

    if (special == 2) {
      // Dizzy: a spiral polyline, rotating, opposite directions in the two eyes
      const float rot = (float)frameNow_ * 0.006f * (leftEye ? 1.f : -1.f);
      const float maxR = minDim * 0.5f - 3.f;
      constexpr int N = 40;
      constexpr float TURNS = 2.5f;
      float px = (float)cx, py = (float)cy;
      for (int i = 1; i <= N; i++) {
        const float f = (float)i / (float)N;
        const float a = rot + f * TURNS * TWO_PI_F;
        const float rr = f * maxR;
        const float x = cx + rr * cosf(a), y = cy + rr * sinf(a);
        s->drawWideLine(roundi(px), roundi(py), roundi(x), roundi(y), 1.2f, COL_PUPIL);
        px = x;
        py = y;
      }
    } else if (h > 6) {
      // pupil + highlight; special 3 = rolled up (pupil pinned to the top)
      const float pr = 4.f + 7.f * clampf(p.pupil, 0.f, 1.f);
      float lx, ly;
      if (special == 3) {
        lx = 0.f;
        ly = -1.f;
      } else {
        lx = clampf(p.lookX, -1.f, 1.f) * LOOK_X_SIGN;
        ly = clampf(p.lookY, -1.f, 1.f);
      }
      float maxDx = w * 0.5f - pr - LOOK_MARGIN;
      float maxDy = h * 0.5f - pr - LOOK_MARGIN;
      if (maxDx < 0.f) maxDx = 0.f;
      if (maxDy < 0.f) maxDy = 0.f;
      const int px = cx + roundi(lx * maxDx), py = cy + roundi(ly * maxDy);
      const int pri = roundi(pr);
      s->fillCircle(px, py, pri, COL_PUPIL);
      const int hr = pri >= 8 ? 3 : 2;
      const int hoff = roundi(pr * 0.4f);
      s->fillCircle(px - hoff, py - hoff, hr, COL_WHITE);
    }

    // top lid: a slab from above whose lower edge follows the brow slant
    float lidTop = clampf(p.lidTop, 0.f, 1.f);
    if (special == 3 && lidTop < 0.45f) lidTop = 0.45f;
    if (lidTop > 0.005f) {
      const int lh = (int)ceilf(h * lidTop);
      const int slant = roundi(clampf(p.browAngle, -1.f, 1.f) * 0.15f * h);
      const int yInner = y0 + lh + slant, yOuter = y0 + lh - slant;   // angry: inner side lower
      const int xl = x0 - 1, xr = x0 + w + 1;
      const int yl = leftEye ? yOuter : yInner;   // screen-left eye: its inner side is on the right
      const int yr = leftEye ? yInner : yOuter;
      s->fillTriangle(xl, y0 - 1, xr, y0 - 1, xr, yr, COL_BG);
      s->fillTriangle(xl, y0 - 1, xr, yr, xl, yl, COL_BG);
    }
    // bottom lid: a black ellipse rising from below, so the eye becomes a happy arc
    const float lidBottom = clampf(p.lidBottom, 0.f, 1.f);
    if (lidBottom > 0.005f) {
      const int lh = (int)ceilf(h * lidBottom);
      const int ry = h;
      const int rx = roundi(w * 0.62f);
      s->fillEllipse(cx, y0 + h - lh + ry, rx, ry, COL_BG);
    }
    s->clearClipRect();
  }

  drawBrow(p, cx, y0, w, leftEye);
}

void Face::drawBrow(const EyeParams& p, int cx, int eyeTop, int eyeW, bool leftEye) {
  lgfx::LGFX_Sprite* s = S(sprite_);
  const float bh = clampf(p.browHeight, -1.f, 1.f);
  const float ba = clampf(p.browAngle, -1.f, 1.f);
  const int len = roundi(eyeW * 0.9f);
  const int baseY = eyeTop - 7 - roundi(bh * 9.f);   // raised brows go up
  const int slant = roundi(ba * 6.f);
  const int xInner = leftEye ? cx + len / 2 : cx - len / 2;
  const int xOuter = leftEye ? cx - len / 2 : cx + len / 2;
  const int yInner = baseY + slant, yOuter = baseY - slant;   // angry: inner end down
  const float intensity = fabsf(ba) > fabsf(bh) ? fabsf(ba) : fabsf(bh);
  const float r = 1.4f + 1.4f * intensity;                    // expressive brows get thicker
  s->drawWideLine(xOuter, yOuter, xInner, yInner, r + 1.6f, COL_BG);   // dark rim: separates the brow when it cuts into the eye
  s->drawWideLine(xOuter, yOuter, xInner, yInner, r, COL_BROW);
}

void Face::drawMouth(Expression e) {
  if (transProgress_ < 0.5f) return;   // the mouth belongs to the expression we are moving to
  lgfx::LGFX_Sprite* s = S(sprite_);
  const uint16_t col = rgb565((uint8_t)clampf(curL_.colR, 0.f, 255.f), (uint8_t)clampf(curL_.colG, 0.f, 255.f),
                              (uint8_t)clampf(curL_.colB, 0.f, 255.f));
  const int cx = MOUTH_CX;

  switch (e) {
    case Expression::Evil: {
      // wide toothy grin: a thick arc band (0° = right, 90° = down) with black ticks as teeth
      const int cy = MOUTH_CY - 16;
      s->fillArc(cx, cy, 28, 20, 15.f, 165.f, col);
      for (int k = 0; k < 6; k++) {
        const float a = (35.f + 22.f * k) * DEG2RAD;
        const float c = cosf(a), sn = sinf(a);
        s->drawWideLine(roundi(cx + 19.f * c), roundi(cy + 19.f * sn), roundi(cx + 29.f * c),
                        roundi(cy + 29.f * sn), 1.f, COL_BG);
      }
      break;
    }
    case Expression::Sad: {
      // frown: the top of a ring centred below the mouth line
      s->fillArc(cx, MOUTH_CY + 20, 24, 21, 215.f, 325.f, col);
      break;
    }
    case Expression::Mocking: {
      // short mouth line with a wagging tongue ("pfff")
      const int y = MOUTH_CY - 8;
      s->drawWideLine(cx - 9, y, cx + 9, y, 1.5f, col);
      const int len = 12 + roundi(3.f * sinf((float)frameNow_ * 0.02f));
      s->fillRoundRect(cx - 5, y, 10, len, 4, COL_TONGUE);
      s->drawFastVLine(cx, y + 3, len - 5, COL_TONGUE_LINE);
      break;
    }
    case Expression::Pleased: {
      s->fillArc(cx, MOUTH_CY - 12, 13, 11, 25.f, 155.f, col);   // small smile
      break;
    }
    default:
      break;
  }
}

// ---------------------------------------------------------------- caption

void Face::layoutCaption() {
  // Called once per showText(): finds where the text wraps to a second line (0 = fits).
  // One or two plain digits are not a caption but a countdown: drawn huge over the eyes.
  captionSplit_ = 0;
  const size_t len = strlen(caption_);
  captionBig_ = len >= 1 && len <= 2;
  for (size_t i = 0; i < len && captionBig_; i++) captionBig_ = caption_[i] >= '0' && caption_[i] <= '9';
  if (captionBig_) return;
  lgfx::LGFX_Sprite* s = S(sprite_);
  s->setFont(&lgfx::fonts::efontJA_10);   // Unicode bitmap font: ASCII + full Cyrillic
  s->setTextSize(1);
  const int maxW = TFT_W - 2 * CAPTION_PAD;
  if (s->textWidth(caption_) <= maxW) return;

  char tmp[sizeof(caption_)];
  memcpy(tmp, caption_, sizeof(tmp));
  const size_t n = strlen(tmp);
  uint8_t bestSpace = 0, bestAny = 0;
  for (size_t i = 1; i < n; i++) {
    if ((((uint8_t)tmp[i]) & 0xC0) == 0x80) continue;   // inside a multi-byte character
    const char saved = tmp[i];
    tmp[i] = 0;
    const bool fits = s->textWidth(tmp) <= maxW;
    tmp[i] = saved;
    if (!fits) break;
    bestAny = (uint8_t)i;
    if (tmp[i] == ' ') bestSpace = (uint8_t)i;
  }
  captionSplit_ = bestSpace ? bestSpace : bestAny;
}

void Face::drawTestPattern() {
  lgfx::LGFX_Sprite* s = S(sprite_);
  s->fillScreen(COL_BG);
  s->fillRect(0, 0, TEST_CORNER, TEST_CORNER, COL_TEST_RED);
  s->fillRect(TFT_W - TEST_CORNER, 0, TEST_CORNER, TEST_CORNER, COL_TEST_GREEN);
  s->fillRect(0, TFT_H - TEST_CORNER, TEST_CORNER, TEST_CORNER, COL_TEST_BLUE);
  s->fillRect(TFT_W - TEST_CORNER, TFT_H - TEST_CORNER, TEST_CORNER, TEST_CORNER, COL_TEST_YELLOW);
  s->drawRect(0, 0, TFT_W, TFT_H, COL_WHITE);
  s->setFont(&lgfx::fonts::efontJA_10);
  s->setTextSize(2);
  s->setTextColor(COL_WHITE);
  s->setTextDatum(lgfx::textdatum_t::middle_center);
  s->drawString("TEST", TFT_W / 2, TFT_H / 2);
  s->setTextSize(1);
}

void Face::drawBigCaption() {
  lgfx::LGFX_Sprite* s = S(sprite_);
  s->setFont(&lgfx::fonts::efontJA_10);
  s->setTextSize(BIG_TEXT_SIZE);
  s->setTextColor(COL_TEXT);
  s->setTextDatum(lgfx::textdatum_t::middle_center);
  const int fh = s->fontHeight();
  const int bandH = fh + 2 * CAPTION_PAD;
  s->fillRect(0, TFT_H / 2 - bandH / 2, TFT_W, bandH, COL_BG);
  s->drawString(caption_, TFT_W / 2, TFT_H / 2);
  s->setTextSize(1);
}

// The New Year pack: a red cap above the eyes, white trim, the tip hanging to one side.
void Face::drawHat() {
  lgfx::LGFX_Sprite* s = S(sprite_);
  const int baseY = HAT_BAND_Y - HAT_BAND_H;
  s->fillTriangle(HAT_X0 + 6, baseY, HAT_X1 - 6, baseY, HAT_TIP_X, HAT_TIP_Y, COL_HAT);
  s->fillRect(HAT_X0, HAT_BAND_Y - HAT_BAND_H, HAT_X1 - HAT_X0, HAT_BAND_H, COL_HAT_TRIM);
  s->fillCircle(HAT_TIP_X + 6, HAT_TIP_Y + HAT_POMPOM_R, HAT_POMPOM_R, COL_HAT_TRIM);
}

void Face::drawCaption() {
  lgfx::LGFX_Sprite* s = S(sprite_);
  s->setFont(&lgfx::fonts::efontJA_10);
  s->setTextSize(1);
  s->setTextColor(COL_TEXT);   // same fore/back = transparent background
  s->setTextDatum(lgfx::textdatum_t::bottom_center);
  const int fh = s->fontHeight();

  if (captionSplit_ == 0) {
    const int bandH = fh + 2 * CAPTION_PAD;
    s->fillRect(0, TFT_H - bandH, TFT_W, bandH, COL_BG);
    s->drawString(caption_, TFT_W / 2, TFT_H - CAPTION_PAD);
    return;
  }
  char line1[sizeof(caption_)];
  memcpy(line1, caption_, sizeof(line1));
  line1[captionSplit_] = 0;
  const char* line2 = caption_ + captionSplit_;
  while (*line2 == ' ') line2++;
  const int bandH = 2 * fh + 3 * CAPTION_PAD;
  s->fillRect(0, TFT_H - bandH, TFT_W, bandH, COL_BG);
  s->drawString(line1, TFT_W / 2, TFT_H - 2 * CAPTION_PAD - fh);
  s->drawString(line2, TFT_W / 2, TFT_H - CAPTION_PAD);
}

}  // namespace troll
