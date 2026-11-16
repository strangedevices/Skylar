// Placeholder for screens not yet built: shows the name and a short note.
#pragma once
#include "../ui/Screen.h"

class StubScreen : public Screen {
 public:
  StubScreen(const char* name, const char* note) : _name(name), _note(note) {}
  const char* name() const override { return _name; }
  void onEnter() override { _drawn = false; }
  void draw(LGFX_Sprite& p, uint32_t) override {
    if (_drawn) return; _drawn = true;
    p.fillScreen(TFT_BLACK);
    p.setTextDatum(middle_center);
    p.setFont(&fonts::Font0);
    p.setTextColor(TFT_WHITE, TFT_BLACK);
    p.setTextSize(3); p.drawString(_name, 120, 100);
    p.setTextSize(1); p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString(_note, 120, 140);
  }
 private:
  const char* _name; const char* _note; bool _drawn = false;
};
