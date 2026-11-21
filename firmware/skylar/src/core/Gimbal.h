// Gimbal: thin wrapper over the BSP Motion with Skylar's limits and gestures.
#pragma once
#include <cstdint>

namespace Gimbal {
constexpr int kPitchMin = 5, kPitchMax = 85;    // degrees, spec section 6
constexpr int kYawPosLimit = 120;               // position-mode window used for gestures
void begin(int defaultPitchHome);               // uses the remembered resting pitch if there is one
void update(uint32_t nowMs, bool allowAdopt);   // saves the resting pitch; adopts a hand-set pitch when at rest
int pitchHome();                                // resting pitch: last set by gesture or by hand
void nudgePitch(int deltaDeg);                  // a direct action: also becomes the resting pitch
void turnYawBy(int deltaDeg);                   // position move, clamped to the window
void home();
void lookTo(int yawDeg, int pitchDeg, int speed);   // absolute, clamped; no logging (used by idle behaviours)
bool moving();
void stop();                                   // halt where it is
void stopRotation();                           // ends rotate(); stops within ~4 degrees
void rotate(int velocity);                     // continuous yaw, -1000..1000; servo feedback is invalid past +/-128 deg
void setPowered(bool on);                      // servo supply; off while recording (mic noise) and for deep idle
int yaw();                                      // degrees as reported by the servo
int pitch();
}
