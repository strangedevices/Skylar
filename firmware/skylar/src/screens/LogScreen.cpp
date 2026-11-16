#include "LogScreen.h"
#include "../core/Log.h"

void LogScreen::scrollBy(int lines) {
  int maxFirst = Log::count() - kVisible; if (maxFirst < 0) maxFirst = 0;
  _first += lines;
  if (_first < 0) _first = 0;
  if (_first > maxFirst) _first = maxFirst;
  _follow = _first >= maxFirst;
  _dirty = true;
}

void LogScreen::onButton(Side side, int idx) {
  if (side == Side::Right) scrollBy(idx == 1 ? -kVisible / 2 : kVisible / 2);
  else if (idx == 1) scrollBy(-100000);
  else { _follow = true; _dirty = true; }
}

void LogScreen::onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) {
  _dragAcc += dy;
  while (_dragAcc >= kLineH) { scrollBy(-1); _dragAcc -= kLineH; }
  while (_dragAcc <= -kLineH) { scrollBy(1); _dragAcc += kLineH; }
}

void LogScreen::draw(LGFX_Sprite& p, uint32_t nowMs) {
  if (Log::revision() != _seenRev) { _seenRev = Log::revision(); _dirty = true; }
  if (!_dirty) return;
  _dirty = false;
  int n = Log::count();
  int maxFirst = n - kVisible; if (maxFirst < 0) maxFirst = 0;
  if (_follow) _first = maxFirst;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0);
  p.setTextSize(1);
  p.setTextDatum(top_left);
  for (int i = 0; i < kVisible; ++i) {
    int li = _first + i; if (li >= n) break;
    const char* s = Log::line(li);
    uint16_t c = strstr(s, "attention") ? TFT_YELLOW : (strstr(s, "error") ? TFT_RED : TFT_LIGHTGREY);
    p.setTextColor(c, TFT_BLACK);
    p.drawString(s, 2, 2 + i * kLineH);
  }
  if (!_follow) { p.setTextColor(TFT_CYAN, TFT_BLACK); p.drawString("v", 230, 226); }
}
