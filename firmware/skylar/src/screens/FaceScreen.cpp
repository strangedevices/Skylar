#include "FaceScreen.h"
#include "../core/Log.h"
#include "../core/Gimbal.h"
#include "../core/Agent.h"
#include <math.h>

static constexpr uint16_t kBg = TFT_BLACK;
static constexpr uint16_t kEye = 0x3E5F;       // mid cyan (dimmer: less panel crosstalk on blink)
static constexpr uint16_t kPupil = TFT_BLACK;
static constexpr uint16_t kMouth = 0x3E5F;
static constexpr uint16_t kHair = 0x780F;      // purple

// Hair: vertical lines every third pixel from the panel top. In the middle they
// reach half way down to the top of the eyes (eye top is y=68, so 34 px); the
// bottom edge follows a circular arc through (0,0), (120,34), (240,0), so the
// lines shrink to nothing at the panel edges where the button columns begin.
static void drawHair(LGFX_Sprite& p) {
  static int16_t len[240];
  static bool ready = false;
  if (!ready) {
    const float h = 34.0f, half = 120.0f;
    const float R = (half * half + h * h) / (2.0f * h);     // 228.8
    const float cy = h - R;
    for (int x = 0; x < 240; ++x) {
      float dx = x - half;
      float v = R * R - dx * dx;
      len[x] = v > 0 ? (int16_t)(cy + sqrtf(v) + 0.5f) : 0;
    }
    ready = true;
  }
  for (int x = 1; x < 240; x += 3)
    if (len[x] > 0) p.drawFastVLine(x, 0, len[x], kHair);
}

ButtonSpec FaceScreen::button(Side side, int idx) const {
  // Lock is on the right: the ToF sensor sits on the left of the head, and a hand reaching a
  // left-side button passed in front of it and raised attention.
  if (side == Side::Left) return idx == 1 ? ButtonSpec{Agent::active() ? "end" : "talk"} : ButtonSpec{"sleep"};
  return idx == 1 ? ButtonSpec{_muted ? "un lock" : "lock"} : ButtonSpec{"snap"};
}

void FaceScreen::onButton(Side side, int idx) {
  if (side == Side::Right && idx == 1) { _muted = !_muted; LOGF("face: %s", _muted ? "locked" : "unlocked"); }
  else if (side == Side::Left && idx == 2) _sleepReq = true;
  else if (side == Side::Left && idx == 1) _talkReq = true;
  else if (side == Side::Right && idx == 2) { setExpression(Expression::Happy, 1500); _snapReq = true; }
}

void FaceScreen::onPanelRelease(int16_t x, int16_t y, bool wasClick) {
  if (!wasClick) return;
  int cx = x - 120, cy = y - 119;
  if (abs(cx) < 40 && abs(cy) < 40) { LOGF("panel centre tap at %d,%d", x, y); _centreTap = true; return; }
  // Touch away from the centre: look there and move the head that way.
  // Horizontal: up to 30 deg of yaw at the panel edge (right = negative yaw).
  // Vertical: up to 15 deg of pitch at the top/bottom edge (top = look up).
  lookAt(cx / 120.0f, cy / 119.0f);
  int yawDelta = (int)(-cx / 120.0f * 30.0f);
  int pitchDelta = (int)(-cy / 119.0f * 15.0f);
  if (abs(cx) >= 20) Gimbal::turnYawBy(yawDelta);
  if (abs(cy) >= 20) Gimbal::nudgePitch(pitchDelta);
  LOGF("face: touch %d,%d -> yaw by %d, pitch by %d", x, y, yawDelta, pitchDelta);
}

void FaceScreen::attention() {
  setExpression(Expression::Alert, 1500);
  lookAt(0, 0);
  LOGF("attention");
}

void FaceScreen::lookAt(float nx, float ny) { _lookX = nx; _lookY = ny; }

void FaceScreen::setExpression(Expression e, uint32_t holdMs) {
  _expr = e;
  _exprUntil = holdMs ? millis() + holdMs : 0;
}

void FaceScreen::draw(LGFX_Sprite& p, uint32_t nowMs) {
  if (_exprUntil && nowMs > _exprUntil) { _expr = _base; _exprUntil = 0; }
  // Idle wander of the gaze every few seconds.
  if (_interest > 0.08f) { _lookX = 0; _lookY = 0; _lastWander = nowMs; }   // watching what is in front
  if (nowMs - _lastWander > 2500 + (nowMs % 2000)) {
    _lastWander = nowMs;
    if (_expr == Expression::Neutral) lookAt(((int)(nowMs / 7) % 100 - 50) / 80.0f, ((int)(nowMs / 11) % 60 - 30) / 90.0f);
  }
  _curX += (_lookX - _curX) * 0.25f;
  _curY += (_lookY - _curY) * 0.25f;
  if (nowMs > _nextBlink) { _blinkStart = nowMs; _nextBlink = nowMs + 2500 + (nowMs % 3000); }
  float blink = 1.0f;
  const uint32_t kBlinkMs = 240;
  if (nowMs - _blinkStart < kBlinkMs) {
    float t = (nowMs - _blinkStart) / (float)kBlinkMs;      // 0..1
    float s = 1.0f - fabsf(t * 2.0f - 1.0f);                 // 0..1..0 triangle
    blink = 1.0f - s * s * (3.0f - 2.0f * s);               // smoothstep ease
  }
  if (_expr == Expression::Sleepy) blink = fminf(blink, 0.25f);
  if (_expr == Expression::Asleep) blink = 0.05f;                 // eyes closed

  p.fillScreen(kBg);
  drawHair(p);
  // Eyes
  const int eyeY = 92, eyeDX = 56, eyeW = 44 + (int)(_interest * 6), eyeH = (_expr == Expression::Alert ? 56 : 48) + (int)(_interest * 14);   // eyes widen as something approaches
  for (int s = -1; s <= 1; s += 2) {
    int ex = 120 + s * eyeDX, ey = eyeY;
    int h = (int)(eyeH * blink); if (h < 3) h = 3;
    int r = std::min(h, eyeW) / 2;
    if (_expr == Expression::Happy) {
      p.fillRoundRect(ex - eyeW / 2, ey - h / 2, eyeW, h, r, kEye);
      p.fillRoundRect(ex - eyeW / 2 - 2, ey - h / 2 + 10, eyeW + 4, h, r, kBg);   // crescent
    } else {
      p.fillRoundRect(ex - eyeW / 2, ey - h / 2, eyeW, h, r, kEye);
      int px = ex + (int)(_curX * 12), py = ey + (int)(_curY * 8);
      int pr = (_expr == Expression::Curious ? 12 : 9) + (int)(_interest * 6);   // and pupils dilate
      if (h > 10) p.fillCircle(px, py, pr, kPupil);
      if (h > 10) p.fillCircle(px - 3, py - 3, 3, kEye);          // glint
    }
  }
  // Brows for curious / thinking
  if (_expr == Expression::Curious || _expr == Expression::Thinking) {
    p.fillRect(120 - eyeDX - 22, eyeY - 40, 44, 5, kEye);
    p.fillRect(120 + eyeDX - 22, eyeY - 44 + (_expr == Expression::Thinking ? 6 : 0), 44, 5, kEye);
  }
  // Listening indicator along the bottom: grey while the front end settles, cyan when it is time to speak.
  if (_listenState) {
    uint16_t c = _listenState == 2 ? kEye : TFT_DARKGREY;
    p.drawRoundRect(30, 222, 180, 12, 6, c);
    if (_listenState == 2) { int w = (int)(_listenLevel * 176); if (w > 176) w = 176; p.fillRoundRect(32, 224, w, 8, 4, c); }
    p.setFont(&fonts::Font0); p.setTextSize(1); p.setTextDatum(middle_center); p.setTextColor(c, kBg);
    p.drawString(_listenState == 2 ? "speak now" : (_listenState == 3 ? "lean in or touch to talk" : "hang on a sec ..."), 120, 214);
  }
  // Mouth
  int my = 170, mw = 70, mh = 6 + (int)(_speak * 30);
  if (_expr == Expression::Happy) { p.fillRoundRect(120 - mw / 2, my - 14, mw, 28, 14, kMouth); p.fillRoundRect(120 - mw / 2, my - 20, mw, 24, 12, kBg); }
  else if (_expr == Expression::Thinking) p.fillRoundRect(120 - 18, my - 3, 36, 6, 3, kMouth);
  else if (_expr == Expression::Sleepy) p.fillRoundRect(120 - 10, my - 3, 20, 6, 3, kMouth);
  else if (_expr == Expression::Asleep) {
    p.fillRoundRect(120 - 8, my - 2, 16, 5, 2, kMouth);
    // drifting z z z
    p.setFont(&fonts::Font0); p.setTextDatum(middle_center); p.setTextColor(kEye, kBg);
    for (int i = 0; i < 3; ++i) {
      int ph = (int)((nowMs / 40 + i * 30) % 90);
      p.setTextSize(1 + i);
      p.drawString("z", 168 + i * 14 + ph / 9, 70 - i * 16 - ph / 6);
    }
  }
  else p.fillRoundRect(120 - mw / 2, my - mh / 2, mw, mh, 4, kMouth);
}
