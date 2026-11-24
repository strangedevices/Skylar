#include "Interview.h"
#include "Gimbal.h"
#include "MoveSense.h"
#include "Recorder.h"
#include "Camera.h"
#include "Sound.h"
#include "Speech.h"
#include "Listen.h"
#include "Log.h"

namespace {
using Interview::Step;
Step st = Step::Idle;
uint32_t since = 0, countdownAt = 0, announceAt = 0;
bool counting = false;
int lastMark = 30;
bool homedAgain = false;
constexpr int kCountdownS = 12;
constexpr int kSideYaw = 90;             // side on: one microphone toward each person

void go(Step s) { st = s; since = millis(); LOGF("interview: %s", Interview::stepName()); }

void photo(int n) {
  char p[96]; snprintf(p, sizeof p, "%s/grab_%03d.jpg", Recorder::sessionPath(), n);
  Sound::shutter();
  bool ok = Camera::saveJpeg(p);
  LOGF("interview: photo %d %s", n, ok ? "saved" : "FAILED");
}

const char* markWord(int s) {
  return s == 10 ? "Ten." : "Five.";
}
}  // namespace

bool Interview::active() { return st != Step::Idle; }
bool Interview::sensesSuspended() { return st == Step::PhotoFirst || st == Step::Countdown || st == Step::Commencing || st == Step::Posing || st == Step::Homing; }   // Homing too: phantom touches while the head is driven back
Step Interview::step() { return st; }
const char* Interview::stepName() {
  switch (st) {
    case Step::PhotoFirst: return "first photo"; case Step::Countdown: return "turn to your guest"; case Step::Commencing: return "commencing";
    case Step::Posing: return "taking position"; case Step::Recording: return "recording"; case Step::Homing: return "returning"; default: return "idle";
  }
}
int Interview::countdownRemaining() {
  if (st != Step::Countdown) return 0;
  if (!counting) return kCountdownS;
  int left = kCountdownS - (int)((millis() - countdownAt) / 1000);
  return left < 0 ? 0 : left;
}

bool Interview::start() {
  if (st != Step::Idle || Recorder::state() != Recorder::State::Idle) return false;
  Listen::stop(); Speech::stop();
  Gimbal::setPowered(true);
  Recorder::newSession("-interview");
  Gimbal::home();
  go(Step::PhotoFirst);
  return true;
}

void Interview::stop() {
  if (st == Step::Idle || st == Step::Homing) return;
  if (st == Step::Recording) { if (Recorder::state() == Recorder::State::Recording) Recorder::stopRecording(); return; }   // update() sees it end
  LOGF("interview: cancelled during %s", stepName());
  Speech::stop();
  Gimbal::home(); homedAgain = true;
  go(Step::Homing);
}

void Interview::update(uint32_t now) {
  if (st == Step::Idle) return;
  if (sensesSuspended()) MoveSense::suppress(1000);     // being turned by hand is expected here
  uint32_t t = now - since;
  switch (st) {
    case Step::PhotoFirst:
      if (t >= 1200) {
        photo(0);
        Speech::say("Interview in twelve seconds. Turn me to face your guest.");
        announceAt = now; counting = false; lastMark = kCountdownS;
        go(Step::Countdown);
      }
      break;
    case Step::Countdown: {
      // The twelve seconds run from the end of the announcement, so the spoken
      // counts line up (muted: the announcement is silent and the clock starts at once).
      if (!counting) {
        if ((now - announceAt >= 800 && !Speech::isSpeaking()) || now - announceAt >= 7000) { counting = true; countdownAt = now; }
        break;
      }
      int left = kCountdownS - (int)((now - countdownAt) / 1000);
      for (int mark = 10; mark >= 5; mark -= 5)
        if (left <= mark && lastMark > mark) { lastMark = mark; Speech::say(markWord(mark)); LOGF("interview: %d seconds", mark); break; }
      if (left <= 0) { Speech::say("Interview commencing."); go(Step::Commencing); }
      break;
    }
    case Step::Commencing:
      // Let the announcement finish, then photograph the guest and take up the pose in one move.
      if (t >= 1500 && (!Speech::isSpeaking() || t >= 5000)) {
        photo(1);
        Gimbal::lookTo(kSideYaw, Gimbal::kPitchMax, 500);
        go(Step::Posing);
      }
      break;
    case Step::Posing:
      if (t >= 2200) {
        if (Recorder::startRecording(true, true)) go(Step::Recording);
        else { LOGF("interview: could not start recording"); Gimbal::home(); homedAgain = true; go(Step::Homing); }
      }
      break;
    case Step::Recording:
      if (Recorder::state() != Recorder::State::Recording) {        // stopped by button, tap or approach
        Gimbal::setPowered(true); homedAgain = false; go(Step::Homing);
      }
      break;
    case Step::Homing:
      // Servo power has only just returned after a recording: send home once it is up.
      if (!homedAgain && t >= 900) { homedAgain = true; Gimbal::home(); }
      if (t >= 3000) { st = Step::Idle; LOGF("interview: done"); }
      break;
    default: break;
  }
}
