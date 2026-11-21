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
  int cur = yaw();
  int target = clampi(cur + deltaDeg, -kYawPosLimit, kYawPosLimit);
  // Detents: a move stops at the centre line and at 90 degrees either side
  // instead of crossing them; a move that starts on a detent may leave it.
  static const int kDetents[] = {0, 90, -90};
  for (int d : kDetents) {
    if (abs(cur - d) <= 2) continue;
    if ((cur < d && target > d) || (cur > d && target < d)) target = d;
  }
  M5StackChan.Motion.moveYaw(target * 10, 400);
  LOGF("gimbal: yaw -> %d", target);
}

void Gimbal::setPowered(bool on) {
  M5StackChan.setServoPowerEnabled(on);
  LOGF("gimbal: servo power %s", on ? "on" : "off");
}

void Gimbal::home() { M5StackChan.Motion.move(0, pitchHomeDeg * 10, 300); LOGF("gimbal: home"); }
void Gimbal::lookTo(int yawDeg, int pitchDeg, int speed) {
  M5StackChan.Motion.move(clampi(yawDeg, -kYawPosLimit, kYawPosLimit) * 10, clampi(pitchDeg, kPitchMin, kPitchMax) * 10, speed);
}
bool Gimbal::moving() { return M5StackChan.Motion.isMoving(); }
void Gimbal::stop() { M5StackChan.Motion.stop(); }
int Gimbal::yaw() { return M5StackChan.Motion.getCurrentYawAngle() / 10; }
int Gimbal::pitch() { return M5StackChan.Motion.getCurrentPitchAngle() / 10; }
