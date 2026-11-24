#include "DanceScreen.h"
#include "../core/Dance.h"
#include "../core/Settings.h"

static const char* const kSpeedName[] = {"slow", "normal", "fast"};

ButtonSpec DanceScreen::button(Side side, int idx) const {
  if (side == Side::Left) {
    if (idx == 1) return {Dance::active() ? "stop" : "dance"};
    static char lbl[16]; snprintf(lbl, sizeof lbl, "speed %s", kSpeedName[Settings::danceSpeed()]); return {lbl};
  }
  if (idx == 1) return {Settings::danceShouts() ? "voice on" : "voice off"};
  return {nullptr};
}

void DanceScreen::onButton(Side side, int idx) {
  if (side == Side::Left && idx == 1) { if (Dance::active()) Dance::stop(); else _start = true; }
  else if (side == Side::Left && idx == 2) Settings::setDanceSpeed((Settings::danceSpeed() + 1) % 3);
  else if (side == Side::Right && idx == 1) Settings::setDanceShouts(!Settings::danceShouts());
}

void DanceScreen::onPanelRelease(int16_t, int16_t, bool wasClick) {
  if (!wasClick) return;
  if (Dance::active()) Dance::stop(); else _start = true;
}

void DanceScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (now - _lastDraw < 120) return;
  _lastDraw = now;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextDatum(middle_center);
  // a bouncing note-ish figure so the page feels alive
  int bounce = (int)(8 * sinf(now / 180.0f));
  uint16_t c = Dance::active() ? TFT_MAGENTA : 0x3E5F;
  p.fillCircle(96, 96 + bounce, 16, c); p.fillRect(108, 40 + bounce, 5, 58, c);
  p.fillCircle(150, 86 - bounce, 16, c); p.fillRect(162, 30 - bounce, 5, 58, c);
  p.fillRect(108, 40 + bounce, 58, 6, c);
  p.setTextSize(3); p.setTextColor(TFT_WHITE, TFT_BLACK);
  p.drawString(Dance::active() ? "Dancing!" : "Dance", 120, 150);
  p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  p.drawString(Dance::active() ? "tap here to stop" : "tap here to start", 120, 178);
  char s[48]; snprintf(s, sizeof s, "speed %s, voice %s", kSpeedName[Settings::danceSpeed()], Settings::danceShouts() ? "on" : "off");
  p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString(s, 120, 200);
  p.drawString("Stops on a tap on my head, a hand", 120, 216);
  p.drawString("close in, or after a minute.", 120, 228);
}
