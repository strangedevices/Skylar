// Settings: the handful of user preferences kept in flash (NVS), changed from
// the Settings and Dance pages or by voice.
#pragma once
#include <Arduino.h>

namespace Settings {
void begin();
void update(uint32_t nowMs);       // writes changes to flash a few seconds after the last one
int volume();                      // 0..255, used for speech, playback, tones and clicks
void setVolume(int v);
int micGain();                     // 1..8 recording gain (M5Unified magnification; 16 corrupts)
void setMicGain(int g);
int danceSpeed();                  // 0 slow, 1 normal, 2 fast
void setDanceSpeed(int s);
bool danceShouts();
void setDanceShouts(bool on);
int voicePitch();                  // local voice pitch, 50..200 percent of the Pico voice (100 = as recorded)
void setVoicePitch(int p);
int memoryDays();                  // conversation summaries older than this are removed by a purge: 15..360 in steps of 15
void setMemoryDays(int d);
bool locked();                     // "lock": no speech, no proximity reactions; kept across restarts
void setLocked(bool on);
}
