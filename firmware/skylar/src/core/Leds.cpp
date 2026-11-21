#include "Leds.h"
#include <M5StackChan.h>

namespace {
float level = 0; int shownKey = -1;
uint32_t flashUntil = 0, lastRefresh = 0;
uint8_t fr = 0, fg = 0, fb = 0; bool flashShown = false;
}

void Leds::begin() { M5StackChan.showRgbColor(0, 0, 0); }
void Leds::setLevel(float v) { level = v < 0 ? 0 : (v > 1 ? 1 : v); }
void Leds::flash(uint8_t r, uint8_t g, uint8_t b, uint32_t ms) { fr = r; fg = g; fb = b; flashUntil = millis() + ms; flashShown = false; }

void Leds::update(uint32_t now) {
  if (flashUntil) {
    if ((int32_t)(now - flashUntil) < 0) { if (!flashShown) { M5StackChan.showRgbColor(fr, fg, fb); flashShown = true; } return; }
    flashUntil = 0; shownKey = -1;
  }
  if (now - lastRefresh < 80) return;              // at most ~12 updates a second
  // Meter: 0..6 LEDs per side, the last one partially lit; colour runs blue -> cyan -> white.
  int steps = (int)(level * 6 * 8 + 0.5f);          // 48 brightness steps across the six LEDs
  if (steps == shownKey) return;
  shownKey = steps; lastRefresh = now;
  uint8_t r = (uint8_t)(level * level * 60), g = (uint8_t)(10 + level * 60), b = (uint8_t)(40 + level * 30);
  for (int i = 0; i < 6; ++i) {
    int part = steps - i * 8; if (part < 0) part = 0; if (part > 8) part = 8;
    uint8_t rr = r * part / 8, gg = g * part / 8, bb = b * part / 8;
    M5StackChan.setRgbColor(i, rr, gg, bb);
    M5StackChan.setRgbColor(6 + i, rr, gg, bb);
  }
  M5StackChan.refreshRgb();
}
