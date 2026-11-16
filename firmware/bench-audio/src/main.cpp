// Skylar bench test: full-duplex audio with M5Unified on the CoreS3.
// Serial commands: 1 = mic only record 1 s, 2 = tone only, 3 = tone + record,
//                  4 = record then play back the recording, s = status
#include <M5Unified.h>

static const int kRate = 16000;
static int16_t* buf = nullptr;
static const size_t kSamples = kRate; // 1 s

static float rmsOf(const int16_t* b, size_t n) {
  double acc = 0; for (size_t i = 0; i < n; ++i) acc += (double)b[i] * b[i];
  return (float)sqrt(acc / n);
}

static void status(const char* tag) {
  Serial.printf("%s: spk enabled %d playing %d | mic enabled %d recording %d\n", tag,
                (int)M5.Speaker.isEnabled(), (int)M5.Speaker.isPlaying(),
                (int)M5.Mic.isEnabled(), (int)M5.Mic.isRecording());
}

static bool record1s(const char* tag) {
  memset(buf, 0, kSamples * sizeof(int16_t));
  uint32_t t0 = millis();
  bool ok = M5.Mic.record(buf, kSamples, kRate, false);
  while (M5.Mic.isRecording()) delay(5);
  uint32_t dt = millis() - t0;
  Serial.printf("%s: record ok %d, took %lu ms, rms %.1f\n", tag, (int)ok, dt, rmsOf(buf, kSamples));
  return ok;
}

void setup() {
  auto cfg = M5.config();
  cfg.internal_mic = true;
  cfg.internal_spk = true;
  M5.begin(cfg);
  Serial.begin(115200);
  delay(300);
  buf = (int16_t*)heap_caps_malloc(kSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  auto mc = M5.Mic.config(); mc.sample_rate = kRate; mc.stereo = false; M5.Mic.config(mc);
  auto sc = M5.Speaker.config(); sc.sample_rate = kRate; M5.Speaker.config(sc);
  M5.Display.setRotation(0); M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2);
  M5.Display.setCursor(8, 8); M5.Display.println("bench-audio");
  Serial.println("bench-audio ready");
  status("boot");
}

void loop() {
  M5.update();
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 's') status("status");
    if (ch == '1') { M5.Speaker.end(); M5.Mic.begin(); status("mic-only begin"); record1s("mic-only"); }
    if (ch == '2') { M5.Mic.end(); M5.Speaker.begin(); M5.Speaker.setVolume(96); status("spk-only begin");
                     M5.Speaker.tone(880, 1000); delay(200); status("spk-only during tone"); delay(900); }
    if (ch == '3') {
      M5.Speaker.begin(); M5.Speaker.setVolume(96); status("both: after spk begin");
      bool micOk = M5.Mic.begin(); Serial.printf("both: mic begin %d\n", (int)micOk); status("both: after mic begin");
      M5.Speaker.tone(880, 1500); delay(100); status("both: during tone");
      record1s("both");
      status("both: after record");
      delay(600);
    }
    if (ch == '4') {
      M5.Speaker.end(); M5.Mic.begin(); record1s("loop record");
      M5.Mic.end(); M5.Speaker.begin(); M5.Speaker.setVolume(128);
      M5.Speaker.playRaw(buf, kSamples, kRate, false);
      while (M5.Speaker.isPlaying()) delay(5);
      Serial.println("loop playback done");
    }
  }
}
