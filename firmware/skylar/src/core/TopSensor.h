// Top touch sensor (Si12T, three zones) with Skylar's own click and swipe
// detection. The BSP detector needs the zones to start in sequence 30 ms
// apart; a fingertip covers two zones at once, so we track the intensity
// centroid across the press instead.
#pragma once
#include <cstdint>

namespace TopSensor {
enum class Event { None, Click, Hold, SwipeForward, SwipeBackward };
void begin();
Event update(uint32_t nowMs);          // call once per loop after M5StackChan.update()
void setFastMode(bool fast);
void setTrace(bool on);               // log every zone change (debug)          // Si12T MS bit: always fast scan vs auto fast/slow
uint8_t lastMax();                     // strongest reading in the last press
float lastTravel();                    // centroid travel in zones, signed
}
