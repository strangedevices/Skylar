#include "MoveSense.h"
#include <M5Unified.h>
#include "Gimbal.h"
#include "Log.h"

namespace {
bool present = false;
uint32_t lastSample = 0, lastUs = 0, suppressUntil = 0, lastSelf = 0;
float gx = 0, gy = 0, gz = 1;            // low-passed gravity direction (g)
float bx = 0, by = 0, bz = 0;            // gyro bias (deg/s)
float rate = 0;                          // yaw rate about vertical
float turnAcc = 0;                       // for resetTurn()/turned()
// external movement detection
uint32_t busySince = 0, quietSince = 0, lastMovedEvent = 0;
float extTurn = 0; bool turning = false;
MoveSense::Event pending = MoveSense::Event::None; float pendingDeg = 0;
}  // namespace

void MoveSense::begin() { present = M5.Imu.isEnabled(); LOGF("imu: %s", present ? "ready" : "not found"); }
bool MoveSense::ok() { return present; }
void MoveSense::suppress(uint32_t ms) { uint32_t u = millis() + ms; if ((int32_t)(u - suppressUntil) > 0) suppressUntil = u; }
float MoveSense::yawRate() { return rate; }
void MoveSense::resetTurn() { turnAcc = 0; }
float MoveSense::turned() { return turnAcc; }

MoveSense::Event MoveSense::poll(float& degrees) {
  Event e = pending; degrees = pendingDeg; pending = Event::None; return e;
}

void MoveSense::update(uint32_t now) {
  if (!present || now - lastSample < 20) return;
  lastSample = now;
  M5.Imu.update();
  auto d = M5.Imu.getImuData();
  uint32_t us = micros(); float dt = lastUs ? (us - lastUs) / 1e6f : 0.02f; lastUs = us;
  if (dt > 0.2f) dt = 0.02f;
  float ax = d.accel.x, ay = d.accel.y, az = d.accel.z;
  float wx = d.gyro.x - bx, wy = d.gyro.y - by, wz = d.gyro.z - bz;
  float amag = sqrtf(ax * ax + ay * ay + az * az);
  float wmag = sqrtf(wx * wx + wy * wy + wz * wz);
  // gravity direction: slow low-pass
  gx += (ax - gx) * 0.05f; gy += (ay - gy) * 0.05f; gz += (az - gz) * 0.05f;
  float gn = sqrtf(gx * gx + gy * gy + gz * gz); if (gn < 0.1f) gn = 1;
  rate = (wx * gx + wy * gy + wz * gz) / gn;
  turnAcc += rate * dt;
  // gyro bias: learn only when clearly still
  if (wmag < 2.0f && fabsf(amag - 1.0f) < 0.05f) { bx += (d.gyro.x - bx) * 0.01f; by += (d.gyro.y - by) * 0.01f; bz += (d.gyro.z - bz) * 0.01f; }

  // Own head motion (or a requested quiet period) is not "being moved".
  bool self = Gimbal::moving() || (int32_t)(now - suppressUntil) < 0;
  if (self) { lastSelf = now; busySince = 0; turning = false; extTurn = 0; return; }
  if (now - lastSelf < 700) return;

  // Moved: sustained rotation or a sustained change in acceleration. A tap on
  // the head is a short impulse and does not last long enough.
  bool busy = wmag > 25.0f || fabsf(amag - 1.0f) > 0.30f;
  if (busy) { if (!busySince) busySince = now; }
  else busySince = 0;
  if (busySince && now - busySince >= 250 && now - lastMovedEvent > 4000) {
    lastMovedEvent = now; pending = Event::Moved; pendingDeg = 0;
    LOGF("imu: moved (gyro %.0f dps, accel %.2f g)", wmag, amag);
  }
  // Turned: integrate rotation about vertical while it is happening; report when it stops.
  if (fabsf(rate) > 8.0f) { extTurn += rate * dt; turning = true; quietSince = 0; }
  else if (turning) {
    if (!quietSince) quietSince = now;
    if (now - quietSince >= 600) {
      if (fabsf(extTurn) >= 20.0f) { pending = Event::Turned; pendingDeg = extTurn; LOGF("imu: turned %.0f degrees", extTurn); }
      turning = false; extTurn = 0;
    }
  }
}
