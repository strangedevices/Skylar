// Memory screen: what Skylar remembers, one item at a time, newest first.
// Conversations (title and summary) and the notes it was asked to keep can be
// read and deleted here; conversations older than a set age can be purged.
// Deleting and purging each ask for a second press.
#pragma once
#include "../ui/Screen.h"
#include "../core/Memory.h"

class MemoryScreen : public Screen {
 public:
  const char* name() const override { return "Memory"; }
  ButtonSpec button(Side side, int idx) const override;
  void onEnter() override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelDrag(int16_t x, int16_t y, int16_t dx, int16_t dy) override;
  void onPanelRelease(int16_t x, int16_t y, bool wasClick) override;
 private:
  void step(int delta);
  void load();
  int _count = 0, _index = 0, _scroll = 0, _lines = 0;
  bool _purgeMode = false, _dirty = true;
  int _dragX = 0, _dragY = 0;
  uint32_t _confirmUntil = 0, _noteUntil = 0;
  char _note[40] = {0};
  Memory::Item* _item = nullptr;     // PSRAM
  bool _have = false;
};