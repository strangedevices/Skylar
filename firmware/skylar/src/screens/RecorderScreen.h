// Recorder screen: level meter, elapsed time, session info; record/play and grab controls.
#pragma once
#include "../ui/Screen.h"

class RecorderScreen : public Screen {
 public:
  const char* name() const override { return "Recorder"; }
  ButtonSpec button(Side side, int idx) const override;
  void onEnter() override { _force = true; }
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
 private:
  bool _force = true;
  uint32_t _lastDraw = 0;
};
