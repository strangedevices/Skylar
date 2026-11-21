// Body LEDs: 12 WS2812 in two rows of six (0-5 left, 6-11 right), via the BSP.
#pragma once
#include <Arduino.h>

namespace Leds {
void begin();
void setLevel(float v);        // 0..1 proximity meter: more LEDs and a warmer colour as v rises
void flash(uint8_t r, uint8_t g, uint8_t b, uint32_t ms);   // all LEDs, then back to the meter
void update(uint32_t nowMs);
}
