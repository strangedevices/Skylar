#include "Personality.h"
#include <M5StackChan.h>
#include "Log.h"
#include "Gimbal.h"
#include "Proximity.h"
#include "Config.h"
#include "../screens/FaceScreen.h"

namespace {
using Personality::State;
FaceScreen* face = nullptr;
State st = State::Attentive;
bool activity = false;
uint32_t lastActivity = 0, stateSince = 0, nextLookAfter = 25000;
bool forceLook = false;

// Look-around sub-state
enum class Phase { Moving, Holding, Returning, Paused };   // Paused: something noticed ahead mid-glance
Phase phase = Phase::Moving;
uint32_t phaseSince = 0, pausedUntil = 0;
int targetYaw = 0, targetPitch = 45, glancesLeft = 0;
// Near-field memory: last proximity count seen per 30-degree yaw sector (-120..+120).
int16_t sector[9]; uint32_t sectorAt[9];

constexpr uint32_t kSettleMs = 8000;        // after activity, wait this long before going home/idle
constexpr uint32_t kDrowsyMs = 5 * 60000;   // no activity for this long -> drowsy
constexpr int kLookSpeed = 150;

uint32_t rnd(uint32_t lo, uint32_t hi) { return lo + esp_random() % (hi - lo + 1); }

void enter(State s, uint32_t now) {
  if (s == st) return;
  LOGF("state: %s -> %s", Personality::stateName(), 
       s == State::Idle ? "Idle" : s == State::LookingAround ? "LookingAround" : s == State::Attentive ? "Attentive" : s == State::Busy ? "Busy" : s == State::Dancing ? "Dancing" : "Drowsy");
  if (st == State::Drowsy) { if (face) face->setBase(Expression::Neutral); M5StackChan.Display().setBrightness(config.brightness); }
  st = s; stateSince = now;
  if (s == State::Drowsy) { if (face) face->setBase(Expression::Sleepy); M5StackChan.Display().setBrightness(40); }
}

void goHome() { Gimbal::home(); if (face) face->lookAt(0, 0); }

bool powerOk() { return Personality::onUsbPower() || M5.Power.getBatteryLevel() > 50; }

void pickTarget() {
  targetYaw = (int)rnd(20, 70) * (esp_random() & 1 ? 1 : -1);
  targetPitch = (int)rnd(30, 60);
  Gimbal::lookTo(targetYaw, targetPitch, kLookSpeed);
  LOGF("look: toward yaw %d pitch %d", targetYaw, targetPitch);
  if (face) face->lookAt(-targetYaw / 70.0f, (45 - targetPitch) / 30.0f);   // eyes lead the head; +yaw is to Skylar's left
}
}  // namespace

void Personality::begin(FaceScreen* f) { face = f; lastActivity = stateSince = millis(); for (auto& s : sector) s = -1; }
void Personality::noteActivity() { activity = true; }
State Personality::state() { return st; }
const char* Personality::stateName() {
  switch (st) { case State::Idle: return "Idle"; case State::LookingAround: return "LookingAround"; case State::Attentive: return "Attentive"; case State::Busy: return "Busy"; case State::Dancing: return "Dancing"; default: return "Drowsy"; }
}
void Personality::lookNow() { if (st == State::Idle) forceLook = true; else LOGF("look: only from Idle (now %s)", stateName()); }

bool Personality::onUsbPower() {
  // The body's INA226 reports battery current: negative while charging. A full
  // battery on USB sits near zero, so VBUS at the head's PMIC is checked too.
  return M5.Power.getVBUSVoltage() > 4200 || M5.Power.isCharging() == m5::Power_Class::is_charging || M5StackChan.getBatteryCurrent() < -0.01f;
}

void Personality::update(uint32_t now, bool onFace, bool busy, bool dancing) {
  if (dancing) { enter(State::Dancing, now); lastActivity = now; activity = false; return; }
  if (st == State::Dancing) { enter(State::Attentive, now); lastActivity = now; }
  if (busy) {
    if (st == State::LookingAround) LOGF("look: interrupted");
    enter(State::Busy, now); lastActivity = now; activity = false; return;
  }
  if (st == State::Busy) { enter(State::Attentive, now); lastActivity = now; }
  if (activity) {
    activity = false; lastActivity = now;
    if (st == State::LookingAround) {
      // If the glance was paused on something, keep facing it; otherwise back to centre.
      if (phase == Phase::Paused) LOGF("look: attention while paused, holding this way");
      else { LOGF("look: interrupted, back to centre"); goHome(); }
    }
    enter(State::Attentive, now);
    return;
  }
  // Something within ~15 cm in the facing direction (below the attention trigger).
  if (Proximity::noticed()) {
    if (st == State::LookingAround) {
      if (phase != Phase::Paused && phase != Phase::Returning) {
        Gimbal::stop(); phase = Phase::Paused;
        LOGF("look: noticed something (count %d) at yaw %d, pausing", Proximity::smoothed(), Gimbal::yaw());
      }
      if (phase == Phase::Paused) { pausedUntil = now + 3000; if (face) { face->lookAt(0, 0); face->setExpression(Expression::Curious, 1500); } }
    } else {
      lastActivity = now;                      // someone is there: no look-arounds, no drowsiness
      if (st == State::Idle || st == State::Drowsy) enter(State::Attentive, now);
      if (face && Proximity::level() < 0.999f) face->setExpression(Expression::Curious, 800);
    }
  }
  uint32_t quiet = now - lastActivity;
  switch (st) {
    case State::Attentive:
      if (quiet >= kSettleMs) { goHome(); nextLookAfter = quiet + rnd(15000, 30000); enter(State::Idle, now); }
      break;
    case State::Idle: {
      if (quiet >= kDrowsyMs && !onUsbPower()) { enter(State::Drowsy, now); break; }
      bool due = forceLook || quiet >= nextLookAfter;
      if (!due) break;
      bool clear = !Proximity::noticed();
      if (onFace && powerOk() && clear) {
        forceLook = false;
        glancesLeft = (int)rnd(1, 2);
        pickTarget(); phase = Phase::Moving; phaseSince = now;
        enter(State::LookingAround, now);
      } else {
        if (forceLook) LOGF("look: not allowed (onFace %d, power %d, clear %d)", (int)onFace, (int)powerOk(), (int)clear);
        forceLook = false;
        nextLookAfter = quiet + 10000;          // ask again in 10 s
      }
      break;
    }
    case State::LookingAround: {
      if (phase == Phase::Paused) {
        if ((int32_t)(now - pausedUntil) >= 0) { LOGF("look: nothing there now, back to centre"); goHome(); phase = Phase::Returning; phaseSince = now; glancesLeft = 0; }
        break;
      }
      uint32_t inPhase = now - phaseSince;
      if (phase == Phase::Moving && inPhase > 600 && (!Gimbal::moving() || inPhase > 4000)) { phase = Phase::Holding; phaseSince = now; }
      else if (phase == Phase::Holding && inPhase > 2500) {
        int idx = (Gimbal::yaw() + 135) / 30; if (idx < 0) idx = 0; if (idx > 8) idx = 8;
        sector[idx] = Proximity::raw(); sectorAt[idx] = now;
        LOGF("look: yaw %d pitch %d prox %d", Gimbal::yaw(), Gimbal::pitch(), Proximity::raw());
        if (--glancesLeft > 0) { pickTarget(); phase = Phase::Moving; }
        else { goHome(); phase = Phase::Returning; }
        phaseSince = now;
      }
      else if (phase == Phase::Returning && inPhase > 600 && (!Gimbal::moving() || inPhase > 4000)) {
        nextLookAfter = (now - lastActivity) + rnd(20000, 45000);
        enter(State::Idle, now);
      }
      break;
    }
    case State::Drowsy:
      if (onUsbPower()) { enter(State::Idle, now); }
      break;
    default: break;
  }
}
