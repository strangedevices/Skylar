#include "Speech.h"
#include <M5Unified.h>
#include "picotts.h"
#include "Log.h"
#include "Recorder.h"
#include "Listen.h"
#include "Settings.h"
#include "Agent.h"

namespace {
constexpr int kRate = 16000;
constexpr size_t kRingSamples = kRate * 12;        // 12 s of audio in PSRAM
constexpr size_t kPreroll = kRate * 1;             // start playing once 1 s is buffered
constexpr size_t kChunk = 2048;                    // 128 ms per speaker chunk
int16_t* ring = nullptr;
volatile size_t head = 0, tail = 0;                // head: written by TTS task, tail: read by update()
volatile bool engineIdle = true;
volatile bool utteranceDone = true;                // idle callback seen since the last say()
bool playing = false;
int16_t* chunkBuf[2];
int chunkIdx = 0;
float lvl = 0;
uint32_t sayAt = 0, firstAudioMs = 0;
bool firstAudioLogged = true;
bool ready = false;
bool muted = false;
volatile bool discard = false;                     // set by stop(): ignore samples until the engine goes idle

size_t available() { return (head + kRingSamples - tail) % kRingSamples; }

void onSamples(int16_t* buf, unsigned count) {
  if (discard) return;
  // TTS task context. Drop samples if the ring is full (12 s backlog is a bug anyway).
  for (unsigned i = 0; i < count; ++i) {
    size_t next = (head + 1) % kRingSamples;
    if (next == tail) break;
    ring[head] = buf[i];
    head = next;
  }
  engineIdle = false;
}
void onIdle() { engineIdle = true; utteranceDone = true; discard = false; }
void onError() { LOGF("speech: engine error, restarting"); picotts_shutdown(); ready = picotts_init(1, onSamples, 0); }
}  // namespace

void Speech::begin() {
  ring = (int16_t*)heap_caps_malloc(kRingSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  for (int i = 0; i < 2; ++i) chunkBuf[i] = (int16_t*)heap_caps_malloc(kChunk * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  uint32_t t0 = millis();
  size_t before = ESP.getFreePsram();
  ready = picotts_init(1, onSamples, 0);           // core 0 at low priority: the UI loop (prio 6) preempts it and it takes the idle time
  if (ready) { picotts_set_idle_notify(onIdle); picotts_set_error_notify(onError); }
  LOGF("speech: pico %s in %lu ms, %u KB PSRAM", ready ? "ready" : "FAILED", millis() - t0, (unsigned)((before - ESP.getFreePsram()) / 1024));
}

bool Speech::say(const char* text) {
  if (!ready || muted) return false;
  if (Agent::active()) return false;               // the online agent has the audio path
  if (Recorder::state() == Recorder::State::Recording) { LOGF("speech: refused, recording"); return false; }
  sayAt = millis(); firstAudioLogged = false; utteranceDone = false;
  // Pico understands inline pitch mark-up; the setting shifts the whole voice.
  int pitch = Settings::voicePitch();
  if (pitch != 100) {
    char buf[240];
    int n = snprintf(buf, sizeof buf, "<pitch level='%d'>%s</pitch>", pitch, text);
    if (n > 0 && n < (int)sizeof buf) picotts_add(buf, n + 1);
    else picotts_add(text, strlen(text) + 1);
  } else
  picotts_add(text, strlen(text) + 1);             // include the NUL so the engine flushes
  LOGF("speech: say \"%s\"", text);
  return true;
}

void Speech::stop() {
  tail = head; discard = !engineIdle; utteranceDone = true;   // drop what the engine is still producing
  M5.Speaker.stop();
  playing = false; lvl = 0;
}

void Speech::setVolume(int v) { Settings::setVolume(v); }
void Speech::setMuted(bool m) { if (m && !muted) { muted = true; stop(); LOGF("speech: muted"); } else if (!m && muted) { muted = false; LOGF("speech: unmuted"); } }
bool Speech::isMuted() { return muted; }
int Speech::volumeNow() { return Settings::volume(); }
bool Speech::isSpeaking() { return playing || available() > 0 || !utteranceDone; }
float Speech::level() { return lvl; }
uint32_t Speech::lastFirstAudioMs() { return firstAudioMs; }

void Speech::update(uint32_t now) {
  size_t avail = available();
  if (!playing) {
    if (avail >= kPreroll || (avail > 0 && utteranceDone)) {
      if (Recorder::state() == Recorder::State::Recording) return;   // mic owns the path
      Listen::stop();
      M5.Speaker.begin();
      M5.Speaker.setVolume(Settings::volume());
      playing = true;
    } else return;
  }
  // Keep two chunks queued on the speaker.
  while (avail > 0 && M5.Speaker.isPlaying(0) < 2) {
    size_t n = std::min(avail, kChunk);
    int16_t* b = chunkBuf[chunkIdx];
    int peak = 0;
    for (size_t i = 0; i < n; ++i) { b[i] = ring[tail]; tail = (tail + 1) % kRingSamples; int a = abs(b[i]); if (a > peak) peak = a; }
    lvl = lvl * 0.6f + (peak / 32768.0f) * 0.4f;
    if (!firstAudioLogged) { firstAudioLogged = true; firstAudioMs = now - sayAt; LOGF("speech: first audio after %lu ms", (unsigned long)firstAudioMs); }
    M5.Speaker.playRaw(b, n, kRate, false, 1, 0);
    chunkIdx ^= 1;
    avail = available();
  }
  if (avail == 0 && utteranceDone && !M5.Speaker.isPlaying(0)) { playing = false; lvl = 0; }
}
