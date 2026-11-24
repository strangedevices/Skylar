#include "TopSensor.h"
#include <M5StackChan.h>
#include "Log.h"

namespace {
bool wasDown = false;
bool holdFired = false;
uint8_t pressMax = 0;
float firstC = 0, lastC = 0;
uint8_t zonesSeen = 0;            // bitmask of zones that read >= 1
uint32_t downAt = 0;
uint8_t lastMaxV = 0; float lastTravelV = 0;
bool trace = false;           // zone trace: set by TopSensor::setTrace
uint8_t lastIn[3] = {0, 0, 0};

bool centroid(const std::array<uint8_t, 3>& in, float& c) {
  int sum = in[0] + in[1] + in[2];
  if (sum == 0) return false;
  c = (0 * in[0] + 1 * in[1] + 2 * in[2]) / (float)sum;
  return true;
}
}  // namespace

void TopSensor::setTrace(bool on) { trace = on; }

void TopSensor::begin() {
  // Bench 16 Nov: low/3 (BSP default) picks up backlight and display noise as
  // phantom touches; low/4 is quiet at brightness 128 and shows only weak
  // (intensity 1, all zones at once) phantoms at 255, which the max >= 2 rule rejects.
  M5StackChan.TouchSensor.setSensitivity(SI12T_Type_Low, SI12T_Sensitivity_Level_4);
  M5StackChan.TouchSensor.setDebounceThresh(30);
  M5StackChan.TouchSensor.recalibrate();
}

uint8_t TopSensor::lastMax() { return lastMaxV; }
float TopSensor::lastTravel() { return lastTravelV; }

TopSensor::Event TopSensor::update(uint32_t now) {
  auto& ts = M5StackChan.TouchSensor;
  const auto& in = ts.getIntensities();
  if (trace && (in[0] != lastIn[0] || in[1] != lastIn[1] || in[2] != lastIn[2])) {
    LOGF("zones %u %u %u @%lu", in[0], in[1], in[2], now);
    memcpy(lastIn, in.data(), 3);
  }
  bool down = ts.isPressed();
  float c;
  bool hasC = centroid(in, c);
  if (down && !wasDown) {
    wasDown = true; downAt = now; pressMax = 0; zonesSeen = 0; holdFired = false;
    firstC = lastC = hasC ? c : 1.0f;
  }
  if (down) {
    uint8_t mx = std::max(in[0], std::max(in[1], in[2]));
    if (mx > pressMax) pressMax = mx;
    for (int i = 0; i < 3; ++i) if (in[i]) zonesSeen |= (1 << i);
    if (hasC) lastC = c;
    // Hold: fires once, while still pressed, after 600 ms of a real (>= 2) touch
    // that has not travelled. Phantoms never reach intensity 2 at brightness 128.
    // A hold changes the resting pitch, and phantom touches reach intensity 2 when the
    // head is tipped back or being driven, so a hold needs a firm (intensity 3) press.
    if (!holdFired && pressMax >= 3 && now - downAt >= 600 && fabsf(lastC - firstC) < 0.6f) {
      holdFired = true; lastMaxV = pressMax;
      LOGF("top: hold (max %u)", pressMax);
      return Event::Hold;
    }
    return Event::None;
  }
  if (!wasDown) return Event::None;
  wasDown = false;
  int nZones = __builtin_popcount(zonesSeen);
  float travel = lastC - firstC;
  lastMaxV = pressMax; lastTravelV = travel;
  uint32_t held = now - downAt;
  if (pressMax < 2) { if (trace) LOGF("top: ignored (max %u, %lu ms)", pressMax, held); return Event::None; }   // noise: logged only with the zone trace on
  if (nZones >= 2 && fabsf(travel) >= 0.6f && held < 1500) {
    LOGF("top: swipe %s (travel %.2f, zones %d, %lu ms)", travel > 0 ? "forward" : "backward", travel, nZones, held);
    return travel > 0 ? Event::SwipeForward : Event::SwipeBackward;
  }
  if (holdFired) return Event::None;      // already acted on the hold
  if (held >= 600) { if (trace) LOGF("top: long weak press ignored (max %u, %lu ms)", pressMax, held); return Event::None; }   // too long for a tap, too weak for a hold
  LOGF("top: click (max %u, %lu ms)", pressMax, held);
  return Event::Click;
}
