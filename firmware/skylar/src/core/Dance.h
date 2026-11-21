// Dance: Skylar dances until attention is raised, for at least five seconds.
#pragma once
#include <Arduino.h>

class FaceScreen;

namespace Dance {
void begin(FaceScreen* face);
void start();
bool active();
bool requestStop();          // attention: returns true and stops if the minimum time has passed
void stop();                 // unconditional
void update(uint32_t nowMs);
}
