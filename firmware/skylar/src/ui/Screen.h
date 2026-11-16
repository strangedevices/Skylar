// A screen owns the centre panel and the four lower side buttons.
// The shell owns the border, the columns and the two top (navigation) buttons.
#pragma once
#include <M5GFX.h>
#include "Layout.h"

enum class Side { Left, Right };

struct ButtonSpec {
  const char* label;   // nullptr = unused button (drawn blank)
};

class Screen {
 public:
  virtual ~Screen() = default;
  virtual const char* name() const = 0;
  // Labels for the lower two buttons of each column (index 1 and 2).
  virtual ButtonSpec button(Side side, int idx) const { return {nullptr}; }
  virtual void onEnter() {}
  virtual void onLeave() {}
  // Called at the UI frame rate. Draw into the panel sprite (240x238, origin 0,0).
  virtual void draw(LGFX_Sprite& panel, uint32_t nowMs) = 0;
  virtual void onButton(Side side, int idx) {}
  // Panel touch events in panel coordinates.
  virtual void onPanelPress(int16_t x, int16_t y) {}
  virtual void onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) {}
  virtual void onPanelRelease(int16_t x, int16_t y, bool wasClick) {}
};
