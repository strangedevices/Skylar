#include "Settings.h"
#include <M5Unified.h>
#include <Preferences.h>
#include "Log.h"

namespace {
Preferences prefs;
int vol = 230, gain = 4, dSpeed = 1, pitch = 150, memDays = 60; bool dShouts = true, lockOn = false;
bool dirty = false; uint32_t changedAt = 0;
void touch() { dirty = true; changedAt = millis(); }
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
}

void Settings::begin() {
  prefs.begin("skylar", false);
  vol = clampi(prefs.getInt("volume", 230), 0, 255);
  gain = clampi(prefs.getInt("micGain", 4), 1, 8);
  dSpeed = clampi(prefs.getInt("danceSpeed", 1), 0, 2);
  dShouts = prefs.getBool("danceShouts", true);
  pitch = clampi(prefs.getInt("voicePitch", 150), 50, 200);
  memDays = clampi(prefs.getInt("memDays", 60), 15, 360);
  lockOn = prefs.getBool("locked", false);
  M5.Speaker.setVolume(vol);
  LOGF("settings: volume %d, mic gain %d, dance speed %d", vol, gain, dSpeed);
}

void Settings::update(uint32_t now) {
  if (!dirty || now - changedAt < 3000) return;
  dirty = false;
  prefs.putInt("volume", vol); prefs.putInt("micGain", gain); prefs.putInt("danceSpeed", dSpeed); prefs.putBool("danceShouts", dShouts); prefs.putInt("voicePitch", pitch); prefs.putInt("memDays", memDays); prefs.putBool("locked", lockOn);
  LOGF("settings: saved (volume %d, mic gain %d)", vol, gain);
}

int Settings::volume() { return vol; }
void Settings::setVolume(int v) { v = clampi(v, 0, 255); if (v == vol) return; vol = v; M5.Speaker.setVolume(vol); touch(); }
int Settings::micGain() { return gain; }
void Settings::setMicGain(int g) { g = clampi(g, 1, 8); if (g == gain) return; gain = g; touch(); }
int Settings::danceSpeed() { return dSpeed; }
void Settings::setDanceSpeed(int s) { s = clampi(s, 0, 2); if (s == dSpeed) return; dSpeed = s; touch(); }
bool Settings::danceShouts() { return dShouts; }
void Settings::setDanceShouts(bool on) { if (on == dShouts) return; dShouts = on; touch(); }
int Settings::voicePitch() { return pitch; }
void Settings::setVoicePitch(int p) { p = clampi(p, 50, 200); if (p == pitch) return; pitch = p; touch(); }
int Settings::memoryDays() { return memDays; }
void Settings::setMemoryDays(int d) { d = clampi((d + 7) / 15 * 15, 15, 360); if (d == memDays) return; memDays = d; touch(); }
bool Settings::locked() { return lockOn; }
void Settings::setLocked(bool on) { if (on == lockOn) return; lockOn = on; touch(); }
