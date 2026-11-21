#include "Gimbal.h"
#include <M5StackChan.h>
#include <Preferences.h>
#include "Log.h"
#include "MoveSense.h"

namespace {
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
// The resting pitch. Skylar may sit on a desk, a tripod or a robot base, so the
// natural angle is whatever a person last set, by gesture or by moving the head
// by hand. Behaviours (looking around, dancing, sleeping, the interview pose)
// never change it. Remembered across restarts.
int pitchHomeDeg = 45;
int savedPitchHome = -1;
uint32_t homeChangedAt = 0;
// Hand-positioning detection
int expectedPitch = 45;              // where the last command sent the pitch
uint32_t lastCommandAt = 0, poweredAt = 0, driftSince = 0;
bool powered = true;
int driftCandidate = 0;
Preferences prefs;

void commanded(int pitchDeg) { expectedPitch = pitchDeg; lastCommandAt = millis(); driftSince = 0; }

void setHome(int deg, const char* why) {
  deg = clampi(deg, Gimbal::kPitchMin, Gimbal::kPitchMax);
  if (deg == pitchHomeDeg) return;
  pitchHomeDeg = deg; homeChangedAt = millis();
  LOGF("gimbal: resting pitch now %d (%s)", deg, why);
}
}  // namespace

void Gimbal::begin(int defaultPitchHome) {
  prefs.begin("skylar", false);
  int stored = prefs.getInt("pitchHome", -1);
  pitchHomeDeg = clampi(stored >= 0 ? stored : defaultPitchHome, kPitchMin, kPitchMax);
  savedPitchHome = stored >= 0 ? pitchHomeDeg : -1;
  M5StackChan.Motion.move(0, pitchHomeDeg * 10, 300);
  commanded(pitchHomeDeg); poweredAt = millis();
  LOGF("gimbal: home yaw 0 pitch %d (%s)", pitchHomeDeg, stored >= 0 ? "remembered" : "default");
}

int Gimbal::pitchHome() { return pitchHomeDeg; }

// A direct action by the person: this is the new resting pitch.
void Gimbal::nudgePitch(int deltaDeg) {
  int target = clampi(pitch() + deltaDeg, kPitchMin, kPitchMax);
  M5StackChan.Motion.movePitch(target * 10, 400);
  commanded(target);
  LOGF("gimbal: pitch -> %d", target);
  setHome(target, "gesture");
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
  lastCommandAt = millis(); driftSince = 0;
  LOGF("gimbal: yaw -> %d", target);
}

void Gimbal::setPowered(bool on) {
  MoveSense::suppress(1500);              // power changes twitch the head
  M5StackChan.setServoPowerEnabled(on);
  powered = on; if (on) poweredAt = millis();
  driftSince = 0;
  LOGF("gimbal: servo power %s", on ? "on" : "off");
}

void Gimbal::home() { M5StackChan.Motion.move(0, pitchHomeDeg * 10, 300); commanded(pitchHomeDeg); LOGF("gimbal: home"); }
void Gimbal::lookTo(int yawDeg, int pitchDeg, int speed) {
  int p = clampi(pitchDeg, kPitchMin, kPitchMax);
  M5StackChan.Motion.move(clampi(yawDeg, -kYawPosLimit, kYawPosLimit) * 10, p * 10, speed);
  commanded(p);
}
bool Gimbal::moving() { return M5StackChan.Motion.isMoving(); }
void Gimbal::stop() { M5StackChan.Motion.stop(); lastCommandAt = millis(); expectedPitch = pitch(); }
void Gimbal::stopRotation() { M5StackChan.Motion.rotateYaw(0); }   // Motion.stop() does NOT stop a velocity rotation
void Gimbal::rotate(int velocity) { MoveSense::suppress(1500); M5StackChan.Motion.rotateYaw(velocity); lastCommandAt = millis(); }
int Gimbal::yaw() { return M5StackChan.Motion.getCurrentYawAngle() / 10; }
int Gimbal::pitch() { return M5StackChan.Motion.getCurrentPitchAngle() / 10; }

// Call every loop. allowAdopt: Skylar is at rest (idle or attentive), so a pitch
// that is not where we sent it means a person moved the head by hand.
void Gimbal::update(uint32_t now, bool allowAdopt) {
  // Save the resting pitch once it has been stable for a while (limits flash wear).
  if (pitchHomeDeg != savedPitchHome && homeChangedAt && now - homeChangedAt >= 5000) {
    prefs.putInt("pitchHome", pitchHomeDeg); savedPitchHome = pitchHomeDeg;
    LOGF("gimbal: resting pitch %d saved", pitchHomeDeg);
  }
  static uint32_t lastCheck = 0;
  if (now - lastCheck < 200) return;
  lastCheck = now;
  if (!allowAdopt || !powered || moving() || now - lastCommandAt < 2500 || now - poweredAt < 2500) { driftSince = 0; return; }
  int p = pitch();
  if (abs(p - expectedPitch) < 6) { driftSince = 0; return; }
  // Off target: must hold still at the new angle for 1.5 s before it counts.
  if (!driftSince || abs(p - driftCandidate) > 2) { driftSince = now; driftCandidate = p; return; }
  if (now - driftSince >= 1500) {
    driftSince = 0; expectedPitch = clampi(p, kPitchMin, kPitchMax);
    setHome(p, "moved by hand");
  }
}
