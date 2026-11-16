#include "Gimbal.h"
#include <M5StackChan.h>
#include "Log.h"

namespace {
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
int pitchHomeDeg = 45;
}

void Gimbal::begin(int pitchHome) {
  pitchHomeDeg = clampi(pitchHome, kPitchMin, kPitchMax);
  M5StackChan.Motion.move(0, pitchHomeDeg * 10, 300);
  LOGF("gimbal: home yaw 0 pitch %d", pitchHomeDeg);
}

void Gimbal::nudgePitch(int deltaDeg) {
  int target = clampi(pitch() + deltaDeg, kPitchMin, kPitchMax);
  M5StackChan.Motion.movePitch(target * 10, 400);
  LOGF("gimbal: pitch -> %d", target);
}

void Gimbal::turnYawBy(int deltaDeg) {
  int target = clampi(yaw() + deltaDeg, -kYawPosLimit, kYawPosLimit);
  M5StackChan.Motion.moveYaw(target * 10, 400);
  LOGF("gimbal: yaw -> %d", target);
}

void Gimbal::setPowered(bool on) {
  M5StackChan.setServoPowerEnabled(on);
  LOGF("gimbal: servo power %s", on ? "on" : "off");
}

void Gimbal::home() { M5StackChan.Motion.move(0, pitchHomeDeg * 10, 300); LOGF("gimbal: home"); }
int Gimbal::yaw() { return M5StackChan.Motion.getCurrentYawAngle() / 10; }
int Gimbal::pitch() { return M5StackChan.Motion.getCurrentPitchAngle() / 10; }
