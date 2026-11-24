#include "Dance.h"
#include "Gimbal.h"
#include "Leds.h"
#include "Speech.h"
#include "Log.h"
#include "Settings.h"
#include "../screens/FaceScreen.h"

namespace {
FaceScreen* face = nullptr;
bool on = false;
uint32_t startedAt = 0, lastBeat = 0, lastShout = 0;
int beat = 0, pattern = 0, lastSay = -1;
constexpr uint32_t kMinMs = 5000;        // attention is ignored before this
constexpr uint32_t kMaxMs = 60000;       // safety cap: servos and battery
uint32_t beatMs() { static const uint32_t b[] = {580, 430, 320}; return b[Settings::danceSpeed()]; }   // slow, normal, fast

const char* kShouts[] = {"Yeah!", "Dance!", "Let's go!", "Woo!", "Oh yeah!", "Come on!", "Uh huh!"};
const uint8_t kColours[][3] = {{120, 0, 90}, {0, 110, 120}, {120, 90, 0}, {0, 120, 30}, {110, 20, 0}, {40, 40, 130}};
const Expression kFaces[] = {Expression::Happy, Expression::Alert, Expression::Happy, Expression::Curious};

void shout() {
  int pick; do { pick = esp_random() % 7; } while (pick == lastSay);
  lastSay = pick; Speech::say(kShouts[pick]);
}

// One move per beat. Patterns change every eight beats.
void move() {
  bool odd = beat & 1;
  switch (pattern) {
    case 0: Gimbal::lookTo(odd ? 55 : -55, 45, 750); break;                              // big side to side
    case 1: Gimbal::lookTo(0, odd ? 22 : 68, 850); break;                                // headbang
    case 2: Gimbal::lookTo(odd ? 40 : -40, odd ? 25 : 68, 800); break;                   // diagonal
    case 3: Gimbal::lookTo(odd ? 18 : -18, 50 + (beat % 4 < 2 ? 12 : -12), 1000); break; // shimmy
    case 4: if (!odd) Gimbal::lookTo((beat & 2) ? 105 : -105, 40, 900); break;           // wide sweep, every other beat
    default: {                                                                            // box step
      static const int ys[] = {-45, 45, 45, -45}, ps[] = {28, 28, 66, 66};
      Gimbal::lookTo(ys[beat % 4], ps[beat % 4], 850); break;
    }
  }
}
}  // namespace

void Dance::begin(FaceScreen* f) { face = f; }
bool Dance::active() { return on; }

void Dance::start() {
  if (on) return;
  on = true; startedAt = lastBeat = millis(); lastShout = startedAt; beat = 0; pattern = esp_random() % 6;
  LOGF("dance: start");
  if (Settings::danceShouts()) Speech::say("Let's go!");
}

void Dance::stop() {
  if (!on) return;
  on = false;
  Speech::stop();
  Gimbal::home();
  if (face) { face->lookAt(0, 0); face->setExpression(Expression::Happy, 1500); }
  LOGF("dance: stop after %lu s", (unsigned long)((millis() - startedAt) / 1000));
}

bool Dance::requestStop() {
  if (!on) return true;
  if (millis() - startedAt < kMinMs) { LOGF("dance: attention ignored, still warming up"); return false; }
  stop();
  return true;
}

void Dance::update(uint32_t now) {
  if (!on) return;
  if (now - startedAt >= kMaxMs) { LOGF("dance: time limit"); stop(); return; }
  if (now - lastBeat < beatMs()) return;
  lastBeat = now; ++beat;
  if (beat % 8 == 0) { int p; do { p = esp_random() % 6; } while (p == pattern); pattern = p; }
  move();
  const uint8_t* c = kColours[beat % 6];
  Leds::flash(c[0], c[1], c[2], 260);
  if (face) {
    face->setExpression(kFaces[beat % 4], beatMs() + 100);
    face->lookAt(((int)(esp_random() % 200) - 100) / 100.0f, ((int)(esp_random() % 120) - 60) / 100.0f);
  }
  if (Settings::danceShouts() && now - lastShout >= 3200 && !Speech::isSpeaking()) { lastShout = now; shout(); }
}
