#pragma once
// Troll Bot — the face on the 128x128 display (LovyanGFX). Implements IFace.
// Everything is drawn procedurally into one sprite in PSRAM and pushed with DMA at FACE_FPS.
// Two eyes with lids, brows and pupils; parameters are eased between expressions so the
// face never snaps. Blinks are random. Idle mode adds glances and slow "breathing".
#include <Arduino.h>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"

namespace troll {

class Face : public IFace {
 public:
  bool begin();
  void startTask();

  // IFace
  void setExpression(Expression e, uint16_t transitionMs = 250) override;
  Expression expression() const override { return expr_; }
  void lookAt(float x, float y, uint16_t ms = 300) override;
  void blink() override;
  void setScreen(bool on) override;
  void flash(uint16_t ms = 120) override;
  void showText(const char* utf8, uint16_t ms) override;
  void setIdle(bool on) override;
  // New Year pack: a red hat with a white trim and a pompom above the eyes while on. Any task.
  void setHat(bool on);

  // Renders one frame. Public so the web panel can request a PNG-ish dump later.
  void renderFrame(uint32_t now);

  // Self-test: for `ms` the face is replaced by a test pattern (red, green, blue and yellow
  // corners, a white frame, the text TEST), whatever the screen state is. Any task.
  void testPattern(uint16_t ms);
  bool ok() const { return gfx_ != nullptr && sprite_ != nullptr; }

 private:
  // Per-eye look, all in 0..1 or -1..1 logical units. Eased from "cur" to "target".
  struct EyeParams {
    float open = 1;        // 0 closed .. 1 open
    float width = 1;       // horizontal scale
    float browAngle = 0;   // -1 sad .. 1 angry (inner end down)
    float browHeight = 0;  // -1 low .. 1 raised
    float pupil = 0.5f;    // pupil size
    float lookX = 0, lookY = 0;
    float lidTop = 0;      // 0..1 extra top lid (squint)
    float lidBottom = 0;   // 0..1 extra bottom lid (smile)
    float special = 0;     // 0 none, 1 X, 2 spiral, 3 rolled up
    // Eased together with the fields above.
    float round = 0.42f;   // corner radius as a fraction of the eye's smaller side (0.5 = pill)
    float shake = 0;       // 0..1 random jitter of the whole face (Scared)
    float breath = 0;      // 0..1 slow breathing of the closed lids (Asleep)
    float colR = 120, colG = 230, colB = 255;   // eye colour, 0..255 each
  };
  static void taskEntry(void* self);
  void loop();
  void targetsFor(Expression e, EyeParams& l, EyeParams& r) const;
  void ease(uint32_t now);
  void drawEye(const EyeParams& p, int cx, int cy, bool leftEye);
  void drawMouth(Expression e);

  // ---- helpers (face task only)
  static void lerpParams(const EyeParams& a, const EyeParams& b, float s, EyeParams& out);
  void  beginTransition(Expression e, uint16_t ms, uint32_t now);
  void  updateBlink(uint32_t now, bool idle);
  float blinkPhase(uint32_t now) const;          // 0 open .. 1 closed
  void  updateGlance(uint32_t now, bool idle);
  void  drawBrow(const EyeParams& p, int cx, int eyeTop, int eyeW, bool leftEye);
  void  layoutCaption();
  void  drawCaption();
  void  drawBigCaption();       // one or two digits across the whole face (the clock prank)
  void  drawHat();
  void  drawTestPattern();

  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  Expression expr_ = Expression::Asleep, pendingExpr_ = Expression::Asleep;
  EyeParams  curL_, curR_, fromL_, fromR_, toL_, toR_;
  uint32_t   transStart_ = 0, transMs_ = 0;
  float      lookX_ = 0, lookY_ = 0, lookFromX_ = 0, lookFromY_ = 0, lookToX_ = 0, lookToY_ = 0;
  uint32_t   lookStart_ = 0, lookMs_ = 0;
  uint32_t   blinkAt_ = 0, blinkStart_ = 0, nextBlinkAt_ = 0;
  uint32_t   flashUntil_ = 0;
  uint32_t   textUntil_ = 0;
  char       text_[48] = {0};
  bool       screenOn_ = true, idle_ = true;
  bool       hat_ = false;             // under mux_
  uint32_t   nextGlanceAt_ = 0;
  void*      gfx_ = nullptr;      // LGFX*
  void*      sprite_ = nullptr;   // LGFX_Sprite*

  // ---- requests from the brain task: written under mux_, consumed once per frame
  uint16_t   pendingTransMs_ = 250;
  uint8_t    exprSeq_ = 0, exprSeqSeen_ = 0;
  float      lookReqX_ = 0, lookReqY_ = 0;
  uint16_t   lookReqMs_ = 300;
  bool       lookDirty_ = false;
  uint8_t    textSeq_ = 0, textSeqSeen_ = 0;
  bool       testOn_ = false;          // test pattern requested (under mux_)
  uint32_t   testUntil_ = 0;

  // ---- animation state owned by the face task
  Expression drawExpr_ = Expression::Asleep;   // the expression being eased towards
  float      transProgress_ = 1;               // 0..1 of the current transition
  uint32_t   frameNow_ = 0;
  bool       glanceActive_ = false;
  uint32_t   glanceStart_ = 0, glanceOutMs_ = 0, glanceHoldMs_ = 0, glanceBackMs_ = 0;
  float      glanceAmpX_ = 0, glanceAmpY_ = 0, glanceX_ = 0, glanceY_ = 0;
  bool       suspiciousRight_ = false;         // Suspicious alternates the side-eye direction
  char       caption_[48] = {0};               // face-task copy of text_
  uint8_t    captionSplit_ = 0;                // byte index where the caption wraps, 0 = one line
  bool       captionBig_ = false;              // caption is 1–2 digits: drawn huge, over the eyes
  TaskHandle_t task_ = nullptr;
};

}  // namespace troll
