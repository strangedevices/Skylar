// Archive screen: browse images and recording sessions on the card.
#pragma once
#include "../ui/Screen.h"

class ArchiveScreen : public Screen {
 public:
  const char* name() const override { return "Archive"; }
  ButtonSpec button(Side side, int idx) const override;
  void onEnter() override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) override;
  void onPanelRelease(int16_t x, int16_t y, bool wasClick) override;
  void showNewestImage();         // select the most recent image
  void step(int delta);           // +1 older, -1 newer
  void refresh() { _dirty = true; }
 private:
  int _index = 0;
  bool _dirty = true;
  bool _wantNewest = false;       // show the newest image once the index is there
  uint32_t _rev = 0;              // the index revision last drawn
  int _dragAcc = 0;
  uint32_t _confirmUntil = 0;     // delete asks for a second press within this time
  char _note[40] = {0};
  uint32_t _noteUntil = 0;
};
