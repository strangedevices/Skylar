// Skylar bench: SVOX Pico TTS (lib/picotts) -> M5Unified speaker on the CoreS3.
// Boot: speaks "Hello, I am Skylar."  Serial: 't' = longer sentence, 's' = status.
// Prints the time from picotts_add() to the engine's idle callback.
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include "picotts.h"

static const uint32_t kRate = PICOTTS_SAMPLE_FREQ_HZ;  // 16000
static const int kChannel = 0;

// The engine hands us 128-sample chunks from a stack buffer and M5.Speaker.playRaw()
// does not copy, so samples are accumulated into rotating PSRAM buffers.
static const size_t kChunk = 1024;   // 64 ms
static const int kBufs = 4;          // playRaw with an explicit channel blocks until a slot frees
static int16_t* bufs[kBufs];
static int cur = 0;
static size_t fill = 0;

static volatile uint32_t tAdd = 0;
static volatile uint32_t tFirst = 0;
static volatile bool idleFlag = false;
static volatile uint32_t tIdle = 0;
static volatile uint32_t samplesOut = 0;

static void flush() {
  if (!fill) return;
  M5.Speaker.playRaw(bufs[cur], fill, kRate, false, 1, kChannel);  // blocks if the queue is full
  cur = (cur + 1) % kBufs;
  fill = 0;
}

static void onSamples(int16_t* samples, unsigned count) {
  if (!tFirst) tFirst = millis();
  samplesOut += count;
  while (count) {
    size_t n = min((size_t)count, kChunk - fill);
    memcpy(bufs[cur] + fill, samples, n * sizeof(int16_t));
    fill += n; samples += n; count -= n;
    if (fill == kChunk) flush();
  }
}

static void onIdle() {
  flush();
  tIdle = millis();
  idleFlag = true;
}

static void onError() { Serial.println("picotts: engine error, needs shutdown/init"); }

static void say(const char* text) {
  Serial.printf("say: \"%s\"\n", text);
  tFirst = 0; samplesOut = 0; idleFlag = false;
  tAdd = millis();
  picotts_add(text, strlen(text) + 1);  // include the NUL so the engine flushes the sentence
}

static void report(const char* tag) {
  Serial.printf("%s: free heap %u, free PSRAM %u (largest block %u)\n", tag,
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

void setup() {
  auto cfg = M5.config();
  cfg.internal_spk = true;
  M5.begin(cfg);
  Serial.begin(115200);
  delay(300);
  auto sc = M5.Speaker.config(); sc.sample_rate = kRate; M5.Speaker.config(sc);
  M5.Speaker.begin();
  M5.Speaker.setVolume(128);
  M5.Display.setRotation(0); M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2);
  M5.Display.setCursor(8, 8); M5.Display.println("bench-tts");

  for (int i = 0; i < kBufs; ++i)
    bufs[i] = (int16_t*)heap_caps_malloc(kChunk * sizeof(int16_t), MALLOC_CAP_SPIRAM);

  report("before init");
  uint32_t t0 = millis();
  picotts_set_idle_notify(onIdle);
  picotts_set_error_notify(onError);
  bool ok = picotts_init(5, onSamples, 1);
  Serial.printf("picotts_init -> %d in %lu ms\n", (int)ok, (unsigned long)(millis() - t0));
  report("after init");
  if (ok) say("Hello, I am Skylar.");
}

void loop() {
  M5.update();
  if (idleFlag) {
    idleFlag = false;
    Serial.printf("done: first audio after %lu ms, idle after %lu ms, %u samples (%.2f s audio)\n",
                  (unsigned long)(tFirst - tAdd), (unsigned long)(tIdle - tAdd),
                  (unsigned)samplesOut, samplesOut / (float)kRate);
  }
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 't') say("The quick brown fox jumps over the lazy dog, while the robot on the desk quietly watches and wonders what to say next.");
    if (ch == 's') report("status");
  }
}
