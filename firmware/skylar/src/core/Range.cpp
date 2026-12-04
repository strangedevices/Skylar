#include "Range.h"
#include <Wire.h>
#include <VL53L0X.h>
#include "Log.h"

namespace {
constexpr int kSda = 2, kScl = 1;
VL53L0X tof;
bool present = false, trace = false;
int hist[3] = {-1, -1, -1}; int hi = 0;
int last = -1;
uint32_t lastAt = 0, lastPoll = 0, lastTrace = 0, count = 0, errors = 0;

void bus() { static bool up = false; if (!up) { Wire.begin(kSda, kScl, 400000); Wire.setTimeOut(20); up = true; } }
}

void Range::begin() {
  bus();
  Wire.beginTransmission(0x29);
  if (Wire.endTransmission() != 0) { LOGF("range: no sensor on port A"); return; }
  tof.setBus(&Wire);
  tof.setTimeout(80);
  if (!tof.init()) { LOGF("range: a device answers at 0x29 but is not a VL53L0X"); return; }
  tof.setMeasurementTimingBudget(33000);
  tof.startContinuous(50);
  present = true;
  LOGF("range: VL53L0X ready on port A");
}

bool Range::ok() { return present; }
int Range::rawMm() { return last; }
uint32_t Range::readings() { return count; }
void Range::setTrace(bool on) { trace = on; }

int Range::mm() {
  if (!present || millis() - lastAt > 400) return -1;
  int a = hist[0], b = hist[1], c = hist[2];
  // Median of three; "nothing in range" (-1) counts as farther than anything.
  auto far = [](int v) { return v < 0 ? 100000 : v; };
  int m = std::max(std::min(far(a), far(b)), std::min(std::max(far(a), far(b)), far(c)));
  return m >= 100000 ? -1 : m;
}

void Range::update(uint32_t now) {
  if (!present || now - lastPoll < 20) return;
  lastPoll = now;
  // Data ready? Never wait for it: the main loop must not block on this sensor.
  if ((tof.readReg(VL53L0X::RESULT_INTERRUPT_STATUS) & 0x07) == 0) {
    if (tof.last_status != 0 && ++errors == 50) LOGF("range: sensor stopped answering");
    return;
  }
  uint8_t status = (tof.readReg(VL53L0X::RESULT_RANGE_STATUS) >> 3) & 0x0F;
  uint16_t r = tof.readReg16Bit(VL53L0X::RESULT_RANGE_STATUS + 10);
  tof.writeReg(VL53L0X::SYSTEM_INTERRUPT_CLEAR, 0x01);
  last = (status == 11 && r > 0 && r < 2500) ? (int)r : -1;      // 11 = a valid range; anything else is no target, weak signal or too much light
  hist[hi] = last; hi = (hi + 1) % 3;
  lastAt = now; ++count; errors = 0;
  if (trace && now - lastTrace >= 200) { lastTrace = now; LOGF("range: %d mm (raw %u, status %u)", last, (unsigned)r, (unsigned)status); }
}

void Range::scan() {
  bus();
  Serial.print("--- port A i2c:");
  for (int a = 8; a < 120; ++a) { Wire.beginTransmission(a); if (Wire.endTransmission() == 0) Serial.printf(" 0x%02X", a); }
  Serial.printf("\nrange sensor %s, %lu readings, latest %d mm\n--- end ---\n", present ? "ready" : "absent", (unsigned long)count, mm());
}