#include "Proximity.h"
#include <M5Unified.h>
#include <algorithm>
#include "Log.h"
#include "Range.h"

namespace {
const uint8_t LTR = 0x23;
bool present = false;
int hist[3] = {0, 0, 0}; int hi = 0;
int filtered = 0, amb = 0;
float smooth = 26;                 // exponential average of the filtered count (~300 ms)
float baseline = 26;               // resting count with nothing in range; tracked slowly
// Thresholds are counts ABOVE the baseline. Palm calibration, baseline 26:
// 20 cm = +16, 15 cm = +56, 12 cm = +105, 10 cm = +160, 7 cm = +265, 5 cm = +675.
// Beyond ~22 cm the signal is inside the noise (+/-6), so that is the limit.
int startAbove = 6;                // reaction begins (~22-25 cm)
int noticeAbove = 16;              // "something is there" (~20 cm)
int attentionAbove = 105;          // approach event (~12 cm)
uint32_t lastSample = 0, closeSince = 0, lastBaseAdj = 0;
bool closeLatched = false, approachFlag = false;
bool lockedV = false;
Proximity::Zone z = Proximity::Zone::Clear;

// With a time-of-flight sensor on the head (core/Range) the same decisions are
// made from millimetres, and the infrared count is ignored: it is blind in
// daylight and reads brightness, not distance. Same distances as the count
// thresholds above.
constexpr int kStartMm = 250, kNoticeMm = 200, kAttentionMm = 120, kRearmMm = 180;
constexpr int kStillMm = 20;                 // a surface that stays within this ...
constexpr uint32_t kStillMs = 60000;         // ... for this long is furniture, not a visitor
int tofMm = -1;                              // distance used for decisions; -1 = nothing in range, or only furniture
int stillRef = -1; uint32_t stillSince = 0;
bool tof() { return Range::ok(); }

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
int Proximity::smoothed() { return (int)smooth; }
int Proximity::base() { return (int)baseline; }
Proximity::Zone Proximity::zone() { return z; }
bool Proximity::approached() { bool f = approachFlag; approachFlag = false; return f && !lockedV; }
void Proximity::setLocked(bool on) { if (on != lockedV) { lockedV = on; approachFlag = false; LOGF("prox: %s", on ? "locked, approaches ignored" : "unlocked"); } }
bool Proximity::locked() { return lockedV; }
bool Proximity::noticed() { if (lockedV) return false; if (tof()) return tofMm >= 0 && tofMm <= kNoticeMm; return smooth - baseline >= noticeAbove; }
void Proximity::setAttentionCount(int c) { attentionAbove = c < 30 ? 30 : c; LOGF("prox: attention at +%d over baseline", attentionAbove); }
void Proximity::setNoticeCount(int c) { noticeAbove = c < 8 ? 8 : c; LOGF("prox: notice at +%d over baseline", noticeAbove); }
int Proximity::attentionAt() { return attentionAbove; }

// 0 where the reaction starts, 1 at the attention threshold, on a log scale.
float Proximity::level() {
  if (lockedV) return 0;
  if (tof()) {
    if (tofMm < 0 || tofMm >= kStartMm) return 0;
    float v = (logf((float)kStartMm) - logf((float)std::max(tofMm, 10))) / (logf((float)kStartMm) - logf((float)kAttentionMm));
    return v > 1 ? 1 : v;
  }
  float d = smooth - baseline;
  if (!present || d <= startAbove) return 0;
  float v = (logf(d) - logf((float)startAbove)) / (logf((float)attentionAbove) - logf((float)startAbove));
  return v > 1 ? 1 : v;
}

float Proximity::cm() {
  if (tof()) return tofMm < 0 ? 30.0f : std::min(30.0f, tofMm / 10.0f);
  int c = (int)(smooth - baseline) + 26;         // table was taken at baseline 26
  if (c >= kCount[0]) return 2.0f;
  for (int i = 0; i < 6; ++i)
    if (c >= kCount[i + 1]) {
      float t = (logf(c) - logf(kCount[i + 1])) / (logf(kCount[i]) - logf(kCount[i + 1]));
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
  smooth = smooth * 0.85f + filtered * 0.15f;
  uint8_t a[4];
  if (M5.In_I2C.readRegister(LTR, 0x88, a, 4, 400000) && !(a[2] == 0xFF && a[3] == 0xFF)) amb = a[2] | (a[3] << 8);

  // Baseline: follows the signal down quickly (things only add reflection) and
  // creeps up one count every 5 s, so a permanently nearer surface is learned in minutes
  // while a hand held for a few seconds is not.
  if (smooth < baseline) baseline = baseline * 0.8f + smooth * 0.2f;
  else if (now - lastBaseAdj >= 5000) { lastBaseAdj = now; if (smooth - baseline > 2) baseline += 1; }

  if (tof()) {
    int mm = Range::mm();
    // Furniture: a reading that has not moved for a minute stops counting until it changes.
    if (mm < 0) { stillRef = -1; stillSince = now; }
    else if (stillRef < 0 || abs(mm - stillRef) > kStillMm) { stillRef = mm; stillSince = now; }
    tofMm = (mm >= 0 && now - stillSince >= kStillMs) ? -1 : mm;
    z = tofMm < 0 ? Zone::Clear : (tofMm < 50 ? Zone::Close : (tofMm < 100 ? Zone::Near : (tofMm <= kNoticeMm ? Zone::Far : Zone::Clear)));
    if (tofMm >= 0 && tofMm <= kAttentionMm) {
      if (!closeSince) closeSince = now;
      if (!closeLatched && now - closeSince >= 250) { closeLatched = true; approachFlag = true; }
    } else {
      closeSince = 0;
      if (tofMm < 0 || tofMm > kRearmMm) closeLatched = false;
    }
    return;
  }
  float d = smooth - baseline;
  z = d >= 675 ? Zone::Close : (d >= 160 ? Zone::Near : (d >= noticeAbove ? Zone::Far : Zone::Clear));

  // Approach event: at or above the attention threshold for 250 ms; re-arms below half of it.
  if (filtered - baseline >= attentionAbove) {
    if (!closeSince) closeSince = now;
    if (!closeLatched && now - closeSince >= 250) { closeLatched = true; approachFlag = true; }
  } else {
    closeSince = 0;
    if (filtered - baseline < attentionAbove / 2) closeLatched = false;
  }
}
