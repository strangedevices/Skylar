// The shell: border status, side columns, screen chain and touch routing.
#pragma once
#include <vector>
#include <M5Unified.h>
#include "Screen.h"

enum class Tier { Local, Tethered, Online };

class Shell {
 public:
  void begin(LGFX_Device& display);
  void addScreen(Screen* s);          // in chain order; first added is the default
  void setDefaultIndex(int i) { _current = i; }
  void update(uint32_t nowMs);
  void setTier(Tier t);
  void setWorking(bool w);
  void setFrameInterval(uint32_t ms) { _frameMs = ms; }
  void goTo(int index);
  void goToScreen(Screen* s) { for (int i = 0; i < (int)_screens.size(); ++i) if (_screens[i] == s) { goTo(i); return; } }
  void next() { goTo((_current + 1) % (int)_screens.size()); }
  void prev() { goTo((_current + (int)_screens.size() - 1) % (int)_screens.size()); }
  static uint32_t lastDrawUs, lastPushUs;   // profiling
  Screen* current() { return _screens.empty() ? nullptr : _screens[_current]; }
  // For the web app: the screens by number, and a button pressed from outside.
  int count() const { return (int)_screens.size(); }
  int currentIndex() const { return _current; }
  Screen* at(int i) { return i >= 0 && i < (int)_screens.size() ? _screens[i] : nullptr; }
  void press(Side side, int appIdx) { if (current() && (appIdx == 1 || appIdx == 2)) { current()->onButton(side, appIdx); _columnsDirty = true; } }

 private:
  void drawBorder(uint32_t nowMs);
  void drawColumns();
  void drawButton(Side side, int idx, bool pressed);
  void handleTouch(uint32_t nowMs);
  int hitButton(int16_t x, int16_t y, Side& side) const;

  LGFX_Device* _d = nullptr;
  LGFX_Sprite _panel;
  std::vector<Screen*> _screens;
  int _current = 0;
  Tier _tier = Tier::Local;
  bool _working = false;
  uint32_t _frameMs = 66;
  uint32_t _lastFrame = 0;
  uint32_t _lastBorder = 0;
  int _borderPhase = 0;
  bool _columnsDirty = true;
  char _lastLabel[2][layout::kButtonCount][16] = {};   // labels as last drawn, per side and index
  // touch state
  bool _down = false;
  bool _inPanel = false;
  Side _pressSide = Side::Left;
  int _pressIdx = -1;
  int16_t _lastX = 0, _lastY = 0, _startX = 0, _startY = 0;
  uint32_t _downAt = 0;
};
