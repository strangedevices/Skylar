// Gimbal: thin wrapper over the BSP Motion with Skylar's limits and gestures.
#pragma once
#include <cstdint>

namespace Gimbal {
constexpr int kPitchMin = 5, kPitchMax = 85;    // degrees, spec section 6
constexpr int kYawPosLimit = 120;               // position-mode window used for gestures
void begin(int pitchHome);
void nudgePitch(int deltaDeg);
void turnYawBy(int deltaDeg);                   // position move, clamped to the window
void home();
void setPowered(bool on);                      // servo supply; off while recording (mic noise) and for deep idle
int yaw();                                      // degrees as reported by the servo
int pitch();
}
