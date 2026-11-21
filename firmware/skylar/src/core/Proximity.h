// Proximity: the head's LTR-553ALS (0x23, internal I2C). IR proximity count
// 0..2047 plus ambient light. Calibrated 21 Nov 2026 with a flat palm at
// 15 pulses / 100 mA: baseline 26, 20 cm 42, 15 cm 82, 10 cm 185, 7 cm 291,
// 5 cm 700, 3 cm and closer saturates at 2047.
#pragma once
#include <Arduino.h>

namespace Proximity {
enum class Zone { Clear, Far, Near, Close };   // >20 cm, 10-20 cm, 5-10 cm, <5 cm
void begin();
void update(uint32_t nowMs);          // samples at 20 Hz
int raw();                            // filtered count
float cm();                           // rough distance estimate, 30 = nothing in range
Zone zone();
bool approached();                    // true once when something comes within ~4 cm and stays 250 ms
int ambient();                        // ALS channel 0 at 96x gain
bool ok();
}
