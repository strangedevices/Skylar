#include "Shell.h"
#include "../core/Log.h"

using namespace layout;

static constexpr uint16_t kColBg = 0x10A2;      // dark grey
static constexpr uint16_t kBtnBg = 0x2124;
static constexpr uint16_t kBtnPressed = 0x4A69;
static constexpr uint16_t kBtnEdge = 0x39E7;
static constexpr uint16_t kBtnText = TFT_WHITE;
static constexpr uint32_t kBorderMs = 80;

uint32_t Shell::lastDrawUs = 0, Shell::lastPushUs = 0;

void Shell::begin(LGFX_Device& display) {
  _d = &display;
  _panel.setPsram(true);
  _panel.setColorDepth(16);
  _panel.createSprite(kPanelW, kPanelH);
  _d->fillScreen(TFT_BLACK);
  _columnsDirty = true;
  if (!_screens.empty()) _screens[_current]->onEnter();
}

void Shell::addScreen(Screen* s) { _screens.push_back(s); }

void Shell::setTier(Tier t) {
  if (_tier != t) { _tier = t; _lastBorder = 0; }
}

void Shell::setWorking(bool w) {
  if (_working != w) { _working = w; _lastBorder = 0; }
}

void Shell::goTo(int index) {
  if (_screens.empty()) return;
  index = ((index % (int)_screens.size()) + (int)_screens.size()) % (int)_screens.size();
  if (index == _current) return;
  _screens[_current]->onLeave();
  _current = index;
  _screens[_current]->onEnter();
  _columnsDirty = true;
  LOGF("screen: %s", _screens[_current]->name());
}

void Shell::drawBorder(uint32_t nowMs) {
  if (_working) {
    if (nowMs - _lastBorder < kBorderMs) return;
    _lastBorder = nowMs;
    _borderPhase = (_borderPhase + 1) % 16;
    // Perimeter walk: 2*(320+240) - 4 = 1116 pixels. Light every pixel whose
    // position along the walk, plus phase, falls in the first half of a 16 cycle.
    auto plot = [&](int pos, int16_t x, int16_t y) {
      bool on = ((pos + _borderPhase) & 15) < 8;
      _d->drawPixel(x, y, on ? TFT_WHITE : TFT_BLACK);
    };
    int pos = 0;
    _d->startWrite();
    for (int16_t x = 0; x < kScreenW; ++x) plot(pos++, x, 0);
    for (int16_t y = 1; y < kScreenH; ++y) plot(pos++, kScreenW - 1, y);
    for (int16_t x = kScreenW - 2; x >= 0; --x) plot(pos++, x, kScreenH - 1);
    for (int16_t y = kScreenH - 2; y >= 1; --y) plot(pos++, 0, y);
    _d->endWrite();
    return;
  }
  if (_lastBorder != 0) return;  // static colour already drawn
  _lastBorder = nowMs;
  uint16_t c = _tier == Tier::Online ? TFT_GREEN : (_tier == Tier::Tethered ? TFT_ORANGE : TFT_RED);
  _d->drawRect(0, 0, kScreenW, kScreenH, c);
}

// Visual slots: 0 top, 1 middle, 2 bottom. The middle slot is screen navigation;
// the top slot shows the screen's button 1 and the bottom slot its button 2.
static constexpr int kNavSlot = 1;
static inline int appIndexForSlot(int slot) { return slot == 0 ? 1 : 2; }

void Shell::drawButton(Side side, int idx, bool pressed) {
  int16_t x = side == Side::Left ? kLeftColX : kRightColX;
  int16_t y = buttonY(idx), h = buttonH(idx);
  _d->fillRect(x, y, kColW, h, pressed ? kBtnPressed : kBtnBg);
  _d->drawRect(x, y, kColW, h, kBtnEdge);
  const char* label = nullptr;
  const bool nav = idx == kNavSlot;
  if (nav) label = side == Side::Left ? "<" : ">";
  else if (current()) label = current()->button(side, appIndexForSlot(idx)).label;
  if (!label) return;
  _d->setTextDatum(middle_center);
  _d->setTextColor(kBtnText, pressed ? kBtnPressed : kBtnBg);
  _d->setFont(&fonts::Font0);
  _d->setTextSize(nav ? 3 : 1);
  // Up to two words stacked: split on the first space.
  const char* sp = strchr(label, ' ');
  if (sp && !nav) {
    char a[12] = {0}; strncpy(a, label, (size_t)std::min<int>(sp - label, 11));
    _d->drawString(a, x + kColW / 2, y + h / 2 - 6);
    _d->drawString(sp + 1, x + kColW / 2, y + h / 2 + 6);
  } else {
    _d->drawString(label, x + kColW / 2, y + h / 2);
  }
}

void Shell::drawColumns() {
  for (int i = 0; i < kButtonCount; ++i) {
    if (current() && i > 0)
      for (int sd = 0; sd < 2; ++sd) {
        const char* l = current()->button(sd == 0 ? Side::Left : Side::Right, i).label;
        strncpy(_lastLabel[sd][i], l ? l : "", sizeof _lastLabel[0][0] - 1);
        _lastLabel[sd][i][sizeof _lastLabel[0][0] - 1] = 0;
      }
    drawButton(Side::Left, i, _down && !_inPanel && _pressSide == Side::Left && _pressIdx == i);
    drawButton(Side::Right, i, _down && !_inPanel && _pressSide == Side::Right && _pressIdx == i);
  }
  _columnsDirty = false;
}

int Shell::hitButton(int16_t x, int16_t y, Side& side) const {
  if (y < kPanelY || y >= kPanelY + kPanelH) return -1;
  if (x >= kLeftColX && x < kLeftColX + kColW) side = Side::Left;
  else if (x >= kRightColX && x < kRightColX + kColW) side = Side::Right;
  else return -1;
  for (int i = 0; i < kButtonCount; ++i)
    if (y >= buttonY(i) && y < buttonY(i) + buttonH(i)) return i;
  return -1;
}

void Shell::handleTouch(uint32_t nowMs) {
  auto t = M5.Touch.getDetail();
  bool pressed = t.isPressed();
  int16_t x = t.x, y = t.y;
  // The FT6336 occasionally returns garbage (seen y=1999); treat it as no touch.
  if (pressed && (x < 0 || x >= kScreenW || y < 0 || y >= kScreenH)) pressed = false;
  Screen* s = current();
  if (pressed && !_down) {
    _down = true; _downAt = nowMs; _startX = _lastX = x; _startY = _lastY = y;
    Side side; int idx = hitButton(x, y, side);
    _inPanel = idx < 0 && x >= kPanelX && x < kPanelX + kPanelW;
    if (idx >= 0) { _pressSide = side; _pressIdx = idx; _columnsDirty = true; }
    else _pressIdx = -1;
    if (_inPanel && s) s->onPanelPress(x - kPanelX, y - kPanelY);
  } else if (pressed && _down) {
    if (_inPanel && s && (x != _lastX || y != _lastY))
      s->onPanelDrag(x - kPanelX, y - kPanelY, x - _lastX, y - _lastY);
    _lastX = x; _lastY = y;
  } else if (!pressed && _down) {
    _down = false;
    bool click = (nowMs - _downAt) < 400 && abs(_lastX - _startX) < 12 && abs(_lastY - _startY) < 12;
    if (_pressIdx >= 0) {
      Side side; int idx = hitButton(_lastX, _lastY, side);
      bool same = idx == _pressIdx && side == _pressSide;
      _columnsDirty = true;
      if (same) {
        if (idx == kNavSlot) { if (side == Side::Left) prev(); else next(); }
        else if (s) s->onButton(side, appIndexForSlot(idx));
      }
      _pressIdx = -1;
    } else if (_inPanel && s) {
      s->onPanelRelease(_lastX - kPanelX, _lastY - kPanelY, click);
    }
  }
}

void Shell::update(uint32_t nowMs) {
  handleTouch(nowMs);
  drawBorder(nowMs);
  // Labels can change on their own (play -> stop -> play), so compare them each pass.
  if (!_columnsDirty && current()) {
    for (int i = 1; i < kButtonCount && !_columnsDirty; ++i)
      for (int sd = 0; sd < 2; ++sd) {
        const char* l = current()->button(sd == 0 ? Side::Left : Side::Right, i).label;
        char* slot = _lastLabel[sd][i];
        if (strncmp(l ? l : "", slot, sizeof _lastLabel[0][0] - 1) != 0) { _columnsDirty = true; break; }
      }
  }
  if (_columnsDirty) drawColumns();
  if (!_frames || nowMs - _lastFrame < _frameMs) return;
  _lastFrame = nowMs;
  Screen* s = current();
  if (!s) return;
  uint32_t a = micros();
  s->draw(_panel, nowMs);
  uint32_t b = micros();
  _panel.pushSprite(_d, kPanelX, kPanelY);
  uint32_t c = micros();
  lastDrawUs = b - a; lastPushUs = c - b;
}
