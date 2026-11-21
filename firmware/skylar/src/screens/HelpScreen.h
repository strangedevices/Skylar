// Help: a scrollable page of what Skylar can do.
#pragma once
#include "../ui/Screen.h"

class HelpScreen : public Screen {
 public:
  const char* name() const override { return "Help"; }
  ButtonSpec button(Side side, int idx) const override {
    if (side == Side::Right) return idx == 1 ? ButtonSpec{"up"} : ButtonSpec{"down"};
    return idx == 1 ? ButtonSpec{"top"} : ButtonSpec{"end"};
  }
  void onEnter() override { _first = 0; _dirty = true; }
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) override;
 private:
  static constexpr int kLineH = 12;
  static constexpr int kVisible = 238 / kLineH;
  int _first = 0; bool _dirty = true; int _dragAcc = 0;
  void scrollBy(int lines);
};
