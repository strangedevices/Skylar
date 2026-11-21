// Recorder: 16 kHz mono WAV capture from the mics to an SD session folder,
// playback of a WAV file, and optional periodic image grabs into the session.
#pragma once
#include <Arduino.h>

namespace Recorder {
enum class State { Idle, Recording, Playing };
constexpr int kRate = 16000;

void begin();
void update(uint32_t nowMs);            // call every loop
bool startRecording(bool stereo = false, bool keepSession = false);   // creates /skylar/recordings/<day>/<time>/audio.wav
void newSession(const char* suffix);    // make the session folder now (for photos before recording); then startRecording(x, true)
float levelLeft(); float levelRight();  // stereo meters
void stopRecording();
bool play(const char* wavPath);         // plays a 16-bit mono/stereo PCM WAV
bool playLast();
void stopPlayback();
void setGrabInterval(int seconds);      // 0 = off
void setPlayVolume(int v);
void setRamOnly(bool on);               // diagnostic: no SD writes during capture              // speaker volume used for playback, 0..255
int grabInterval();
void grabNow();                         // one image into the current session (or /skylar/images)

State state();
uint32_t elapsedMs();                   // of the current recording or playback
float level();                          // 0..1 recent peak, for meters and the face mouth
const char* sessionPath();              // current or last session folder
const char* lastWav();
int grabCount();
}
