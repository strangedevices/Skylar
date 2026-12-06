#include "Personality.h"
#include "Eyes.h"
#include "Scribe.h"
#include "Memory.h"
#include "VoiceCache.h"
#include "Clock.h"
#include <M5StackChan.h>
#include "Log.h"
#include "Gimbal.h"
#include "Proximity.h"
#include "Config.h"
#include "Agent.h"
#include "VoiceCache.h"
#include "Speech.h"
#include "Camera.h"
#include <SD.h>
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

// ---- Phrases. Short, because local synthesis takes about a second to start.
// Speech itself refuses when muted, so nothing here needs to check.
struct Lines { const char* const* v; int n; int last; };
// Voice: Skylar is curious, a little cheeky and fond of company. Lines are
// reactions a character would have, not status reports, so that the local
// personality and a cloud speech agent later feel like the same creature.
const char* const kNotice[] = {"Oh, hello you.", "Well, who is this?", "Ooh. Something is here.", "Hello? I see you.", "What have we here?", "Oh! Company."};
const char* const kLook[] = {"Interesting.", "Hmm.", "Huh.", "Ooh, what is that?", "Well well.", "I wonder."};
const char* const kNoCommand[] = {"Never mind then.", "Suit yourself.", "I am all ears, when you are ready.", "Cat got your tongue?", "Okay. Maybe later."};
const char* const kDrowsy[] = {"I am getting sleepy.", "So quiet. My eyes are heavy.", "A little nap sounds nice."};
const char* const kWake[] = {"Mmm. I am up.", "Oh! I was dreaming.", "Back again. Did I miss anything?", "I was only resting my eyes."};
const char* const kMuse[] = {"I wonder what is for dinner.", "La la la.", "Nice and quiet.", "I like it here.", "Just thinking my thoughts.", "Anyone there?"};
const char* const kPowerOn[] = {"Mmm, power. Thank you.", "Ah, that is the good stuff.", "Charging. Lovely."};
const char* const kPowerOff[] = {"Okay, I am on my own now.", "Unplugged. Adventure time.", "Running on battery."};
const char* const kLowBat[] = {"I am getting hungry. My battery is low.", "Feed me. I need a charge."};
const char* const kSleep[] = {"Nighty night.", "Night night.", "Time for my nap.", "Going to sleep now."};
const char* const kLookOk[] = {"Sure, let me see.", "Ooh, yes.", "Having a look."};
const char* const kMoved[] = {"Whoa!", "Hey, careful with me!", "Wheee.", "Where are we going?", "Oh! We are moving."};
const char* const kTurned[] = {"Ooh, a new view.", "Well, this is different.", "Now what am I looking at?"};
const char* const kBoot[] = {"Hello! Skylar here.", "Hello. I am awake.", "Hi! I am Skylar."};
#define LINES(a) Lines{a, (int)(sizeof(a) / sizeof(a[0])), -1}
Lines lNotice = LINES(kNotice), lLook = LINES(kLook), lNoCommand = LINES(kNoCommand), lDrowsy = LINES(kDrowsy), lWake = LINES(kWake),
      lMuse = LINES(kMuse), lPowerOn = LINES(kPowerOn), lPowerOff = LINES(kPowerOff), lLowBat = LINES(kLowBat), lBoot = LINES(kBoot), lSleep = LINES(kSleep), lLookOk = LINES(kLookOk), lMoved = LINES(kMoved), lTurned = LINES(kTurned);
uint32_t lastSpoke = 0;
constexpr uint32_t kChatterGapMs = 6000;    // never two remarks closer than this

// percent: chance of speaking at all. force: ignore the gap (boot, low battery).
bool say(Lines& l, int percent = 100, bool force = false) {
  uint32_t now = millis();
  if (!force && now - lastSpoke < kChatterGapMs) return false;
  if (Agent::active() || (Agent::endedMs() && now - Agent::endedMs() < 8000)) return false;   // let a conversation settle before the local voice chips in
  if ((int)(esp_random() % 100) >= percent) return false;
  if (Speech::isSpeaking()) return false;
  int pick; do { pick = esp_random() % l.n; } while (l.n > 1 && pick == l.last);
  l.last = pick;
  if (!Speech::say(l.v[pick])) return false;
  lastSpoke = now;
  return true;
}

// Resting expression per state.
Expression baseFor(State s) {
  switch (s) {
    case State::LookingAround: return Expression::Curious;
    case State::Drowsy: return Expression::Sleepy;
    case State::Asleep: return Expression::Asleep;
    case State::Dancing: return Expression::Happy;
    default: return Expression::Neutral;       // Idle, Attentive, Busy
  }
}

// Power and battery remarks
bool usbKnown = false, usbState = false; uint32_t usbChangedAt = 0; bool usbPending = false;
bool lowBatSaid = false;
uint32_t noticedSince = 0, lastNoticeSay = 0, nextMuseAt = 0;
bool servosOffForSleep = false, lookRequested = false;
uint32_t lastLookPhoto = 0;
constexpr uint32_t kLookPhotoEveryMs = 4 * 60000;   // at most one look-around photo every four minutes
int bowStage = 0;
constexpr uint32_t kSleepAfterDrowsyMs = 10 * 60000;
constexpr uint32_t kSleepGraceMs = 4000;

void enter(State s, uint32_t now) {
  if (s == st) return;
  LOGF("state: %s -> %s", Personality::stateName(), 
       s == State::Idle ? "Idle" : s == State::LookingAround ? "LookingAround" : s == State::Attentive ? "Attentive" : s == State::Busy ? "Busy" : s == State::Dancing ? "Dancing" : s == State::Asleep ? "Asleep" : "Drowsy");
  State from = st;
  if (from == State::Drowsy || from == State::Asleep) M5StackChan.Display().setBrightness(config.brightness);
  st = s; stateSince = now;
  if (face) face->setBase(baseFor(s));
  if (s == State::Drowsy) { M5StackChan.Display().setBrightness(40); say(lDrowsy); }
  else if (s == State::Asleep) M5StackChan.Display().setBrightness(8);
  else if (from == State::Drowsy || from == State::Asleep) say(lWake, 100, true);
  else if (s == State::LookingAround) say(lLook, 35);
  if (s == State::Idle) nextMuseAt = now + rnd(4 * 60000, 8 * 60000);
}

void goHome() { Gimbal::home(); if (face) face->lookAt(0, 0); }

bool powerOk() { return Personality::onUsbPower() || M5.Power.getBatteryLevel() > 50; }

void pickTarget() {
  targetYaw = (int)rnd(20, 70) * (esp_random() & 1 ? 1 : -1);
  targetPitch = Gimbal::pitchHome() + (int)rnd(0, 30) - 15;   // around the resting pitch (clamped by lookTo)
  Gimbal::lookTo(targetYaw, targetPitch, kLookSpeed);
  LOGF("look: toward yaw %d pitch %d", targetYaw, targetPitch);
  if (face) face->lookAt(-targetYaw / 70.0f, (Gimbal::pitchHome() - targetPitch) / 30.0f);   // eyes lead the head; +yaw is to Skylar's left
}
}  // namespace

void Personality::begin(FaceScreen* f) {
  face = f; lastActivity = stateSince = millis(); for (auto& s : sector) s = -1;
  for (Lines* l : {&lNotice, &lLook, &lNoCommand, &lDrowsy, &lWake, &lMuse, &lPowerOn, &lPowerOff, &lLowBat, &lBoot, &lSleep, &lLookOk, &lMoved, &lTurned})
    for (int i = 0; i < l->n; ++i) VoiceCache::want(l->v[i]);
}
void Personality::noteActivity() { activity = true; }
State Personality::state() { return st; }
const char* Personality::stateName() {
  switch (st) { case State::Idle: return "Idle"; case State::LookingAround: return "LookingAround"; case State::Attentive: return "Attentive"; case State::Busy: return "Busy"; case State::Dancing: return "Dancing"; case State::Asleep: return "Asleep"; default: return "Drowsy"; }
}
void Personality::lookNow() { if (st == State::Idle) forceLook = true; else LOGF("look: only from Idle (now %s)", stateName()); }

bool Personality::onUsbPower() {
  // The body's INA226 reports battery current: negative while charging. A full
  // battery on USB sits near zero, so VBUS at the head's PMIC is checked too.
  return M5.Power.getVBUSVoltage() > 4200 || M5.Power.isCharging() == m5::Power_Class::is_charging || M5StackChan.getBatteryCurrent() < -0.01f;
}

bool Personality::asleep() { return st == State::Asleep; }

// Sleep: head bows, eyes close, screen nearly off, LEDs dark, servos unpowered
// after the head has settled. Nothing moves or speaks until woken by a tap,
// a touch on the screen or a close approach.
void Personality::sleep() {
  if (st == State::Asleep) return;
  uint32_t now = millis();
  say(lSleep, 100, true);
  Gimbal::lookTo(0, 8, 300);
  if (face) face->lookAt(0, 0.6f);
  servosOffForSleep = false; bowStage = 0;
  enter(State::Asleep, now);
}

bool Personality::wake() {
  if (st != State::Asleep) return false;
  uint32_t now = millis();
  // The press, tap or voice that asked for sleep also shakes the robot and puts
  // a hand in front of it; ignore wake triggers until things have settled.
  if (now - stateSince < kSleepGraceMs) return false;
  if (servosOffForSleep) { Gimbal::setPowered(true); servosOffForSleep = false; }
  enter(State::Attentive, now);        // restores brightness, expression, says a wake line
  lastActivity = now; activity = false;
  goHome();
  return true;
}

void Personality::requestLook() { lookRequested = true; }

// Picked up, pushed or carried.
void Personality::moved() {
  if (st == State::Asleep) { if (wake()) LOGF("moved while asleep: woke"); return; }
  if (st == State::Dancing) return;
  activity = true;
  if (face) face->setExpression(Expression::Alert, 1500);
  say(lMoved);
}

// The whole robot was rotated on its base: what it remembered about its
// surroundings no longer lines up.
void Personality::turned(float degrees) {
  if (st == State::Asleep || st == State::Dancing) return;
  activity = true;
  for (auto& s : sector) s = -1;
  LOGF("turned %.0f degrees: proximity memory cleared", degrees);
  if (face) { face->setExpression(Expression::Curious, 2000); face->lookAt(degrees > 0 ? -0.8f : 0.8f, 0); }
  say(lTurned, 70);
}

void Personality::event(Event e) {
  switch (e) {
    case Event::Boot: say(lBoot, 100, true); break;
    case Event::NoCommand: say(lNoCommand, 60); break;
  }
}

static void trackPower(uint32_t now) {
  static uint32_t lastCheck = 0;
  if (now - lastCheck < 1000) return;
  lastCheck = now;
  bool usb = Personality::onUsbPower();
  if (!usbKnown) { usbKnown = true; usbState = usb; return; }
  if (usb != usbState && !usbPending) { usbPending = true; usbChangedAt = now; }
  if (usbPending && now - usbChangedAt >= 3000) {            // debounce: must hold for 3 s
    usbPending = false;
    if (usb != usbState) { usbState = usb; LOGF("power: %s", usb ? "USB connected" : "on battery"); say(usb ? lPowerOn : lPowerOff, 100, true); if (usb) lowBatSaid = false; }
  }
  int bat = M5.Power.getBatteryLevel();
  if (!usb && bat > 0 && bat < 20 && !lowBatSaid) { lowBatSaid = true; LOGF("power: battery low (%d%%)", bat); say(lLowBat, 100, true); }
}

void Personality::update(uint32_t now, bool onFace, bool busy, bool dancing) {
  trackPower(now);
  if (st == State::Asleep) {
    // The servos may have only just been powered up again (after a listening
    // window), and a move sent in that moment is lost, so the bow is repeated.
    uint32_t t = now - stateSince;
    if (!servosOffForSleep) {
      if (bowStage == 0 && t >= 700) { Gimbal::lookTo(0, 8, 300); bowStage = 1; }
      else if (bowStage == 1 && t >= 1800) { Gimbal::lookTo(0, 8, 300); bowStage = 2; }
      else if (t >= 5000) { LOGF("sleep: head at yaw %d pitch %d, servos off", Gimbal::yaw(), Gimbal::pitch()); Gimbal::setPowered(false); servosOffForSleep = true; }
    }
    activity = false; lookRequested = false;
    return;
  }
  if (dancing) { enter(State::Dancing, now); lastActivity = now; activity = false; return; }
  if (st == State::Dancing) { enter(State::Attentive, now); lastActivity = now; }
  if (busy) {
    if (st == State::LookingAround) LOGF("look: interrupted");
    enter(State::Busy, now); lastActivity = now; activity = false; return;
  }
  if (st == State::Busy) { enter(State::Attentive, now); lastActivity = now; }
  if (lookRequested) {                      // asked for by voice: allowed whatever the power state
    lookRequested = false; activity = false; lastActivity = now;
    say(lLookOk, 100, true);
    glancesLeft = 3; pickTarget(); phase = Phase::Moving; phaseSince = now;
    enter(State::LookingAround, now);
    return;
  }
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
  // Remark on something noticed, once it has stayed ~1.2 s without becoming full attention.
  if (Proximity::noticed()) {
    if (!noticedSince) noticedSince = now;
    // Only on the Face screen: on other pages a hand near the screen is just someone using it.
    if (onFace && now - noticedSince >= 1200 && Proximity::level() < 0.999f && (lastNoticeSay == 0 || now - lastNoticeSay > 25000)) {
      if (say(lNotice)) lastNoticeSay = now;
    }
  } else noticedSince = 0;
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
      if (nextMuseAt && (int32_t)(now - nextMuseAt) >= 0) { say(lMuse, 60); nextMuseAt = now + rnd(4 * 60000, 8 * 60000); }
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
        // Every so often keep a picture of what was seen, if nothing is close.
        // Not while a network job is running: the camera loses frames then, and the job's upload has timed out.
      if (!Proximity::noticed() && !Eyes::busy() && !Scribe::busy() && !VoiceCache::fetching() && !Memory::fetching() && (lastLookPhoto == 0 || now - lastLookPhoto >= kLookPhotoEveryMs)) {
          lastLookPhoto = now;
          SD.mkdir("/skylar/images");
          char path[64]; auto dt = Clock::now();
          if (dt.date.year >= 2024) snprintf(path, sizeof path, "/skylar/images/look_%04d%02d%02d_%02d%02d%02d.jpg", dt.date.year, dt.date.month, dt.date.date, dt.time.hours, dt.time.minutes, dt.time.seconds);
          else snprintf(path, sizeof path, "/skylar/images/look_%lu.jpg", (unsigned long)now);
          bool ok = Camera::saveJpeg(path);
          LOGF("look: photo %s %s", path, ok ? "saved" : "FAILED");
        }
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
      else if (now - stateSince >= kSleepAfterDrowsyMs) sleep();
      break;
    default: break;
  }
}
