// Range: an optional time-of-flight distance sensor on PORT.A (external I2C,
// G2 SDA / G1 SCL). The M5Stack ToF unit is a VL53L0X at 0x29: millimetres to
// the nearest surface in a 25 degree cone, to about 2 m indoors. Unlike the
// head's infrared proximity count it measures distance, not reflected
// brightness, so skin, cloth and daylight do not change what a number means.
// Absent sensor: ok() is false and nothing else happens.
#pragma once
#include <Arduino.h>

namespace Range {
void begin();
void update(uint32_t nowMs);       // main loop; a new reading about every 50 ms
bool ok();                         // a sensor answered at start-up
int mm();                          // latest distance, median of three; -1 when nothing is in range or the reading is stale
int rawMm();                       // the last single reading, -1 when out of range
uint32_t readings();               // count since start
void setTrace(bool on);            // log five readings a second
void scan();                       // print what answers on PORT.A
}