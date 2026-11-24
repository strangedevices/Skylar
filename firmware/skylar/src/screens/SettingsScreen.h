// Settings page: volume, microphone gain, clock and battery. Network and API
// settings will get a page of their own.
#pragma once
#include "../ui/Screen.h"

class SettingsScreen : public Screen {
 public:
  const char* name() const override { return "Settings"; }
  ButtonSpec button(Side side, int idx) const override;
  void onEnter() override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelPress(int16_t x, int16_t y) override;
  void onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) override;
  void onPanelRelease(int16_t x, int16_t y, bool wasClick) override;
 private:
  void slide(int16_t x, int16_t y);
  void adjustClock(int delta);
  int _drag = 0;            // 0 none, 1 volume, 2 mic gain
  int _field = 3;           // clock field: 0 year 1 month 2 day 3 hour 4 minute
  uint32_t _lastDraw = 0;
};
