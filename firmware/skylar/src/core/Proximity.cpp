#include "Proximity.h"
#include <M5Unified.h>
#include <algorithm>
#include "Log.h"

namespace {
const uint8_t LTR = 0x23;
bool present = false;
int hist[3] = {0, 0, 0}; int hi = 0;
int filtered = 0, amb = 0;
uint32_t lastSample = 0, closeSince = 0;
bool closeLatched = false, approachFlag = false;
Proximity::Zone z = Proximity::Zone::Clear;

bool wr(uint8_t reg, uint8_t v) { return M5.In_I2C.writeRegister8(LTR, reg, v, 400000); }

// Calibration table (count -> cm), interpolated in log space.
const int kCount[] = {2047, 700, 291, 185, 82, 42, 30};
const float kCm[] = {3, 5, 7, 10, 15, 20, 30};
}  // namespace

void Proximity::begin() {
  present = M5.In_I2C.readRegister8(LTR, 0x86, 400000) == 0x92;
  if (!present) { LOGF("prox: LTR-553 not found"); return; }
  wr(0x82, 0x60 | (3 << 3) | 4);     // PS_LED: 60 kHz, 100 % duty, 100 mA
  wr(0x83, 15);                      // 15 IR pulses: the longest reach it has
  wr(0x84, 0x00);                    // proximity every 50 ms
  wr(0x85, 0x01);                    // ALS 100 ms integration, 100 ms rate
  wr(0x80, 0x1D);                    // ALS active, gain 96x
  wr(0x81, 0x03);                    // proximity active
  LOGF("prox: LTR-553 ready");
}

bool Proximity::ok() { return present; }
int Proximity::raw() { return filtered; }
int Proximity::ambient() { return amb; }
Proximity::Zone Proximity::zone() { return z; }
bool Proximity::approached() { bool f = approachFlag; approachFlag = false; return f; }

float Proximity::cm() {
  if (filtered >= kCount[0]) return 2.0f;
  for (int i = 0; i < 6; ++i)
    if (filtered >= kCount[i + 1]) {
      float t = (logf(filtered) - logf(kCount[i + 1])) / (logf(kCount[i]) - logf(kCount[i + 1]));
      return kCm[i + 1] + (kCm[i] - kCm[i + 1]) * t;
    }
  return 30.0f;
}

void Proximity::update(uint32_t now) {
  if (!present || now - lastSample < 50) return;
  lastSample = now;
  uint8_t b[2];
  if (!M5.In_I2C.readRegister(LTR, 0x8D, b, 2, 400000) || b[1] == 0xFF) return;   // 0xFF high byte = bus glitch (seen as ~1800 spikes)
  hist[hi] = ((b[1] & 0x07) << 8) | b[0]; hi = (hi + 1) % 3;
  int s[3] = {hist[0], hist[1], hist[2]}; std::sort(s, s + 3);
  filtered = s[1];                                                                // median of 3
  uint8_t a[4];
  if (M5.In_I2C.readRegister(LTR, 0x88, a, 4, 400000) && !(a[2] == 0xFF && a[3] == 0xFF)) amb = a[2] | (a[3] << 8);

  // Zones with hysteresis-free thresholds from the calibration.
  z = filtered >= 700 ? Zone::Close : (filtered >= 185 ? Zone::Near : (filtered >= 42 ? Zone::Far : Zone::Clear));

  // Approach event: within ~4 cm (count >= 1000) for 250 ms; re-arms below 300 (~7 cm).
  if (filtered >= 1000) {
    if (!closeSince) closeSince = now;
    if (!closeLatched && now - closeSince >= 250) { closeLatched = true; approachFlag = true; }
  } else {
    closeSince = 0;
    if (filtered < 300) closeLatched = false;
  }
}
