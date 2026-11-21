// MoveSense: the head's IMU (BMI270). Detects Skylar being moved or turned by
// someone, as opposed to moving its own head, and measures rotation about the
// vertical axis for manoeuvres the servo feedback cannot cover.
#pragma once
#include <Arduino.h>

namespace MoveSense {
enum class Event { None, Moved, Turned };
void begin();
void update(uint32_t nowMs);          // ~50 Hz
Event poll(float& degrees);           // Turned carries the signed angle about vertical
void suppress(uint32_t ms);           // own motion expected: ignore for this long
float yawRate();                      // deg/s about the vertical axis (gravity), bias corrected
void resetTurn();                     // start measuring a turn
float turned();                       // degrees turned about vertical since resetTurn()
bool ok();
}
