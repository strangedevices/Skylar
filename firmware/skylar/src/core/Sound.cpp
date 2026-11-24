#include "Sound.h"
#include <M5Unified.h>
#include "Recorder.h"
#include "Listen.h"
#include "Settings.h"

namespace {
constexpr int kRate = 16000;
constexpr int kLen = kRate * 110 / 1000;       // 110 ms: two clicks 60 ms apart
int16_t* buf = nullptr;

void build() {
  buf = (int16_t*)heap_caps_malloc(kLen * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  uint32_t s = 0xC0FFEE;
  for (int i = 0; i < kLen; ++i) {
    s = s * 1664525u + 1013904223u;
    float noise = ((int)((s >> 16) & 0xFFFF) - 32768) / 32768.0f;
    float t1 = i / (float)kRate, t2 = t1 - 0.060f;
    float env = expf(-t1 * 220.0f) + (t2 >= 0 ? 0.8f * expf(-t2 * 160.0f) : 0);   // open, then close
    buf[i] = (int16_t)(noise * env * 26000);
  }
}
}  // namespace

void Sound::shutter() {
  if (Recorder::state() == Recorder::State::Recording || Listen::isListening()) return;
  if (!buf) build();
  M5.Speaker.begin();
  M5.Speaker.setVolume(Settings::volume());
  M5.Speaker.playRaw(buf, kLen, kRate, false, 1, 1);      // channel 1, so it never queues behind speech
}
