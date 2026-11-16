#include "RecorderScreen.h"
#include "../core/Recorder.h"
#include "../core/Log.h"

using Recorder::State;

ButtonSpec RecorderScreen::button(Side side, int idx) const {
  auto st = Recorder::state();
  if (side == Side::Left) {
    if (idx == 1) return {st == State::Recording ? "stop" : "rec"};
    return {st == State::Playing ? "stop" : "play"};
  }
  if (idx == 1) {
    static char lbl[12];
    int g = Recorder::grabInterval();
    if (g == 0) strcpy(lbl, "grab off"); else snprintf(lbl, sizeof lbl, "grab %ds", g);
    return {lbl};
  }
  return {"snap"};
}

void RecorderScreen::onButton(Side side, int idx) {
  auto st = Recorder::state();
  if (side == Side::Left && idx == 1) { if (st == State::Recording) Recorder::stopRecording(); else if (st == State::Idle) Recorder::startRecording(); }
  else if (side == Side::Left && idx == 2) { if (st == State::Playing) Recorder::stopPlayback(); else if (st == State::Idle && !Recorder::playLast()) LOGF("recorder: nothing to play"); }
  else if (side == Side::Right && idx == 1) { int g = Recorder::grabInterval(); Recorder::setGrabInterval(g == 0 ? 5 : (g == 5 ? 15 : (g == 15 ? 60 : 0))); }
  else if (side == Side::Right && idx == 2) Recorder::grabNow();
  _force = true;
}

void RecorderScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (!_force && now - _lastDraw < 100) return;
  _force = false; _lastDraw = now;
  auto st = Recorder::state();
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextDatum(top_left);
  p.setTextSize(2); p.setTextColor(TFT_WHITE, TFT_BLACK);
  p.drawString(st == State::Recording ? "RECORDING" : (st == State::Playing ? "PLAYING" : "Recorder"), 8, 8);
  if (st == State::Recording && (now / 500) % 2) p.fillCircle(224, 15, 7, TFT_RED);
  // elapsed
  uint32_t ms = Recorder::elapsedMs();
  char t[16]; snprintf(t, sizeof t, "%02lu:%02lu.%lu", (unsigned long)(ms / 60000), (unsigned long)((ms / 1000) % 60), (unsigned long)((ms / 100) % 10));
  p.setTextSize(4); p.setTextColor(st == State::Idle ? TFT_DARKGREY : TFT_CYAN, TFT_BLACK);
  p.drawString(t, 20, 50);
  // level meter
  int w = (int)(Recorder::level() * 220);
  p.drawRect(10, 110, 222, 18, TFT_DARKGREY);
  p.fillRect(11, 111, w, 16, w > 180 ? TFT_RED : (w > 120 ? TFT_YELLOW : TFT_GREEN));
  // session info
  p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  const char* sp = Recorder::sessionPath();
  p.drawString(sp[0] ? sp + 19 : "no session yet", 10, 140);   // strip "/skylar/recordings/"
  char g[40]; snprintf(g, sizeof g, "grabs: %d   interval: %ds", Recorder::grabCount(), Recorder::grabInterval());
  p.drawString(g, 10, 156);
  const char* lw = Recorder::lastWav();
  p.drawString(lw[0] ? "last: audio.wav ready" : "last: none", 10, 172);
  p.setTextColor(TFT_DARKGREY, TFT_BLACK);
  p.drawString("rec / play on the left, grabs on the right", 10, 220);
}
