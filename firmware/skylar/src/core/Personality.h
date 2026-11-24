// Personality: the offline state machine. Home is head front and centre. When
// nothing is going on Skylar may look around, but only with power to spare
// (battery above 50 % or on USB power) and nothing close in front.
#pragma once
#include <Arduino.h>

class FaceScreen;

namespace Personality {
enum class State { Idle, LookingAround, Attentive, Busy, Drowsy, Dancing, Asleep };
void begin(FaceScreen* face);
void noteActivity();                               // touch, gesture, voice, approach, serial
enum class Event { Boot, NoCommand };              // things main tells the personality about
void event(Event e);
void update(uint32_t nowMs, bool onFace, bool busy, bool dancing);   // busy = listening, speaking, recording, playing, camera live
State state();
const char* stateName();
bool onUsbPower();
void moved();                                      // IMU: picked up or pushed
void turned(float degrees);                        // IMU: rotated on its base
void requestLook();                                // voice: look around now, three glances
void sleep();                                      // real sleep until woken
bool wake();                                       // false if not asleep, or still inside the settle period after falling asleep
bool asleep();
void lookNow();                                    // debug: start a look-around if allowed
}
