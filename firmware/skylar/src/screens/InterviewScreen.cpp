#include "InterviewScreen.h"
#include "../core/Interview.h"
#include "../core/Recorder.h"
#include "../core/Log.h"

ButtonSpec InterviewScreen::button(Side side, int idx) const {
  if (side == Side::Left) {
    if (idx == 1) return {Interview::active() ? "stop" : "start"};
    return {Recorder::state() == Recorder::State::Playing ? "stop" : "play"};
  }
  return {nullptr};
}

void InterviewScreen::onButton(Side side, int idx) {
  if (side != Side::Left) return;
  if (idx == 1) { if (Interview::active()) Interview::stop(); else if (!Interview::start()) LOGF("interview: cannot start now"); }
  else if (!Interview::active()) { if (Recorder::state() == Recorder::State::Playing) Recorder::stopPlayback(); else Recorder::playLast(); }
}

void InterviewScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (now - _lastDraw < 100) return;
  _lastDraw = now;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextDatum(top_left);
  p.setTextSize(2); p.setTextColor(TFT_WHITE, TFT_BLACK);
  p.drawString("Interview", 8, 8);
  bool rec = Interview::step() == Interview::Step::Recording;
  if (rec && (now / 500) % 2) p.fillCircle(224, 15, 7, TFT_RED);
  p.setTextColor(Interview::active() ? 0x3E5F : TFT_DARKGREY, TFT_BLACK);
  p.drawString(Interview::active() ? Interview::stepName() : "ready", 8, 36);
  // elapsed
  uint32_t ms = rec ? Recorder::elapsedMs() : 0;
  char t[16]; snprintf(t, sizeof t, "%02lu:%02lu", (unsigned long)(ms / 60000), (unsigned long)((ms / 1000) % 60));
  bool counting = Interview::step() == Interview::Step::Countdown;
  if (counting) snprintf(t, sizeof t, "  %2d", Interview::countdownRemaining());
  p.setTextSize(4); p.setTextColor(rec ? TFT_CYAN : (counting ? TFT_YELLOW : TFT_DARKGREY), TFT_BLACK);
  p.drawString(t, 60, 70);
  // one meter per microphone
  p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  const char* names[2] = {"left mic", "right mic"};
  float lv[2] = {Recorder::levelLeft(), Recorder::levelRight()};
  for (int i = 0; i < 2; ++i) {
    int y = 122 + i * 34;
    p.drawString(names[i], 10, y);
    int w = (int)(lv[i] * 4 * 220); if (w > 220) w = 220;
    p.drawRect(10, y + 11, 222, 14, TFT_DARKGREY);
    if (rec) p.fillRect(11, y + 12, w, 12, w > 180 ? TFT_RED : (w > 120 ? TFT_YELLOW : TFT_GREEN));
  }
  p.setTextColor(TFT_DARKGREY, TFT_BLACK);
  p.drawString("Photo of you, 12 s to turn me to", 8, 196);
  p.drawString("your guest, photo, then stereo. Tap", 8, 208);
  p.drawString("my head or come close to stop.", 8, 220);
}
