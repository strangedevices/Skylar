// Interview screen: start/stop, the current step, and a level meter per microphone.
#pragma once
#include "../ui/Screen.h"

class InterviewScreen : public Screen {
 public:
  const char* name() const override { return "Interview"; }
  ButtonSpec button(Side side, int idx) const override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
 private:
  uint32_t _lastDraw = 0;
};
