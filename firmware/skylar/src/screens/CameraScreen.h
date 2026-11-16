// Camera screen: live view from the GC0308 scaled into the panel, shutter saves a JPEG.
#pragma once
#include "../ui/Screen.h"

class CameraScreen : public Screen {
 public:
  const char* name() const override { return "Camera"; }
  ButtonSpec button(Side side, int idx) const override;
  void onEnter() override;
  void onLeave() override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelRelease(int16_t x, int16_t y, bool wasClick) override;
 private:
  void shutter();
  uint32_t _lastFrame = 0;
  uint32_t _flashUntil = 0;
  uint32_t _frames = 0, _partial = 0, _lastStat = 0;
  char _status[40] = {0};
  bool _live = false;
};
