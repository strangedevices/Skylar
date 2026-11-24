// Dance page: start a dance without having to be heard, and its settings.
#pragma once
#include "../ui/Screen.h"

class DanceScreen : public Screen {
 public:
  const char* name() const override { return "Dance"; }
  ButtonSpec button(Side side, int idx) const override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelRelease(int16_t x, int16_t y, bool wasClick) override;
  bool takeStart() { bool s = _start; _start = false; return s; }   // main switches to the Face and starts the dance
 private:
  bool _start = false;
  uint32_t _lastDraw = 0;
};
