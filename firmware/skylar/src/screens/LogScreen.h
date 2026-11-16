// Log screen: scrollable view of the activity log.
#pragma once
#include "../ui/Screen.h"

class LogScreen : public Screen {
 public:
  const char* name() const override { return "Log"; }
  ButtonSpec button(Side side, int idx) const override {
    if (side == Side::Right) return idx == 1 ? ButtonSpec{"up"} : ButtonSpec{"down"};
    return idx == 1 ? ButtonSpec{"top"} : ButtonSpec{"end"};
  }
  void onEnter() override { _follow = true; _dirty = true; }
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) override;

 private:
  static constexpr int kLineH = 12;
  static constexpr int kVisible = 238 / kLineH;   // 19 lines
  int _first = 0;            // index of first visible line
  bool _follow = true;       // stick to the newest line
  bool _dirty = true;
  uint32_t _seenRev = 0;
  int _dragAcc = 0;
  void scrollBy(int lines);
};
