// Interview: a recorder variant for two people facing each other across Skylar.
// Photo of the interviewer, then a spoken 30 second countdown with all senses
// suspended while the person turns Skylar's body to face the guest, photo of
// the guest, then one move to side-on and face up so a microphone points at
// each person, and a stereo recording until stopped.
#pragma once
#include <Arduino.h>

namespace Interview {
enum class Step { Idle, PhotoFirst, Countdown, Commencing, Posing, Recording, Homing };
bool start();
void stop();                 // ends the recording, or cancels the set-up
bool active();
bool sensesSuspended();      // true from start until the recording begins: ignore touch, proximity and movement
Step step();
const char* stepName();
int countdownRemaining();    // seconds left in the countdown, 0 otherwise
void update(uint32_t nowMs);
}
