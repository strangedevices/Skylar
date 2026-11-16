#include "FaceScreen.h"
#include "../core/Log.h"
#include "../core/Gimbal.h"
#include <math.h>

static constexpr uint16_t kBg = TFT_BLACK;
static constexpr uint16_t kSkin = 0x2945;      // deep blue-grey face plate
static constexpr uint16_t kEye = 0x7FFF;       // pale cyan
static constexpr uint16_t kPupil = TFT_BLACK;
static constexpr uint16_t kMouth = 0x7FFF;

ButtonSpec FaceScreen::button(Side side, int idx) const {
  if (side == Side::Left) return idx == 1 ? ButtonSpec{_muted ? "un mute" : "mute"} : ButtonSpec{"sleep"};
  return idx == 1 ? ButtonSpec{"talk"} : ButtonSpec{"snap"};
}

void FaceScreen::onButton(Side side, int idx) {
  if (side == Side::Left && idx == 1) { _muted = !_muted; LOGF("face: %s", _muted ? "muted" : "unmuted"); }
  else if (side == Side::Left && idx == 2) { setExpression(Expression::Sleepy, 3000); LOGF("face: sleep (stub)"); }
  else if (side == Side::Right && idx == 1) { setExpression(Expression::Thinking, 2000); LOGF("face: talk (stub)"); }
  else if (side == Side::Right && idx == 2) { setExpression(Expression::Happy, 1500); LOGF("face: snap (stub)"); }
}

void FaceScreen::onPanelRelease(int16_t x, int16_t y, bool wasClick) {
  if (!wasClick) return;
  int cx = x - 120, cy = y - 119;
  if (abs(cx) < 40 && abs(cy) < 40) { LOGF("panel centre tap at %d,%d", x, y); attention(); return; }
  // Touch away from the centre: look there and turn the head that way.
  lookAt(cx / 120.0f, cy / 119.0f);
  int yawDelta = (int)(-cx / 120.0f * 60.0f);   // touch on the right = turn right = negative yaw
  Gimbal::turnYawBy(yawDelta);
  LOGF("face: touch %d,%d -> yaw by %d", x, y, yawDelta);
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
  if (nowMs - _lastWander > 2500 + (nowMs % 2000)) {
    _lastWander = nowMs;
    if (_expr == Expression::Neutral) lookAt(((int)(nowMs / 7) % 100 - 50) / 80.0f, ((int)(nowMs / 11) % 60 - 30) / 90.0f);
  }
  _curX += (_lookX - _curX) * 0.25f;
  _curY += (_lookY - _curY) * 0.25f;
  if (nowMs > _nextBlink) { _blinkStart = nowMs; _nextBlink = nowMs + 2500 + (nowMs % 3000); }
  float blink = 1.0f;
  if (nowMs - _blinkStart < 150) blink = fabsf((nowMs - _blinkStart) - 75) / 75.0f;
  if (_expr == Expression::Sleepy) blink = fminf(blink, 0.25f);

  p.fillScreen(kBg);
  p.fillRoundRect(10, 8, 220, 222, 28, kSkin);
  // Eyes
  const int eyeY = 92, eyeDX = 56, eyeW = 44, eyeH = _expr == Expression::Alert ? 56 : 48;
  for (int s = -1; s <= 1; s += 2) {
    int ex = 120 + s * eyeDX, ey = eyeY;
    int h = (int)(eyeH * blink); if (h < 3) h = 3;
    if (_expr == Expression::Happy) {
      p.fillEllipse(ex, ey, eyeW / 2, h / 2, kEye);
      p.fillEllipse(ex, ey + 10, eyeW / 2 + 2, h / 2, kSkin);     // crescent
    } else {
      p.fillEllipse(ex, ey, eyeW / 2, h / 2, kEye);
      int px = ex + (int)(_curX * 12), py = ey + (int)(_curY * 8);
      int pr = _expr == Expression::Curious ? 12 : 9;
      if (h > 10) p.fillCircle(px, py, pr, kPupil);
      if (h > 10) p.fillCircle(px - 3, py - 3, 3, kEye);          // glint
    }
  }
  // Brows for curious / thinking
  if (_expr == Expression::Curious || _expr == Expression::Thinking) {
    p.fillRect(120 - eyeDX - 22, eyeY - 40, 44, 5, kEye);
    p.fillRect(120 + eyeDX - 22, eyeY - 44 + (_expr == Expression::Thinking ? 6 : 0), 44, 5, kEye);
  }
  // Mouth
  int my = 170, mw = 70, mh = 6 + (int)(_speak * 30);
  if (_expr == Expression::Happy) { p.fillEllipse(120, my, mw / 2, 14, kMouth); p.fillEllipse(120, my - 8, mw / 2, 12, kSkin); }
  else if (_expr == Expression::Thinking) p.fillRoundRect(120 - 18, my - 3, 36, 6, 3, kMouth);
  else if (_expr == Expression::Sleepy) p.fillRoundRect(120 - 10, my - 3, 20, 6, 3, kMouth);
  else p.fillRoundRect(120 - mw / 2, my - mh / 2, mw, mh, 4, kMouth);
}
