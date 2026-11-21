// Personality: the offline state machine. Home is head front and centre. When
// nothing is going on Skylar may look around, but only with power to spare
// (battery above 50 % or on USB power) and nothing close in front.
#pragma once
#include <Arduino.h>

class FaceScreen;

namespace Personality {
enum class State { Idle, LookingAround, Attentive, Busy, Drowsy, Dancing };
void begin(FaceScreen* face);
void noteActivity();                               // touch, gesture, voice, approach, serial
void update(uint32_t nowMs, bool onFace, bool busy, bool dancing);   // busy = listening, speaking, recording, playing, camera live
State state();
const char* stateName();
bool onUsbPower();
void lookNow();                                    // debug: start a look-around if allowed
}
