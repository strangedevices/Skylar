// Skylar bench: full-duplex audio on the CoreS3 without M5.Mic / M5.Speaker.
//
// M5Unified drives the microphone and the speaker as two separate users of
// I2S port 1, so the mic returns garbage while the speaker runs. Here the
// port is opened once with a TX and an RX channel sharing MCLK, BCK and WS,
// and the ES7210 (mics) and AW88298 (amp) are set up over I2C directly.
//
// Serial keys:
//   1  measure 1 s of mic, speaker path silent, amp off   (baseline)
//   2  measure 1 s of mic, speaker path silent, amp on
//   3  measure 1 s of mic while a 1 kHz tone plays at the current level
//   4  measure 3 s of mic, amp on and silent  (talk during it: speech level)
//   5  measure 3 s of mic with the tone       (talk during it: speech + echo)
//   a/b/c/d  tone amplitude 500 / 2000 / 6000 / 16000 (of 32767)
//   x/y/z  mic gain 0 / 15 / 33 dB (33 is M5Unified's setting)
//   D  dump the last capture (left channel) as base64 WAV
//   s  status
#include <M5Unified.h>
#include "driver/i2s_std.h"
#include "mbedtls/base64.h"

static const int kRate = 16000;
static const gpio_num_t kMclk = GPIO_NUM_0, kBck = GPIO_NUM_34, kWs = GPIO_NUM_33,
                        kDout = GPIO_NUM_13, kDin = GPIO_NUM_14;

static i2s_chan_handle_t txChan = nullptr, rxChan = nullptr;
static volatile int toneAmp = 0;      // 0 = silence
static int toneLevel = 2000;
static volatile uint32_t txWrites = 0, txShort = 0;

static int16_t* cap = nullptr;        // interleaved stereo
static size_t capFrames = 0;
static const size_t kCapMax = kRate * 3;

// ---- codecs --------------------------------------------------------------
static bool es7210(uint8_t reg, uint8_t v) {
  return M5.In_I2C.writeRegister(0x40, reg, &v, 1, 400000);
}
static bool aw88298(uint8_t reg, uint16_t v) {
  uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)v };
  return M5.In_I2C.writeRegister(0x36, reg, b, 2, 400000);
}
static void ampEnable(bool on) {
  if (on) {
    M5.In_I2C.bitOn(0x58, 0x02, 0b00000100, 400000);   // AW9523: amp reset released
    aw88298(0x61, 0x0673);   // boost off
    aw88298(0x04, 0x4040);   // I2SEN=1 AMPPD=0 PWDN=0
    aw88298(0x05, 0x0008);   // unmuted
    aw88298(0x06, 0x14C3);   // I2S, BCK 16*2, 16 kHz
    aw88298(0x0C, 0x0064);   // volume
  } else {
    aw88298(0x04, 0x4000);
    M5.In_I2C.bitOff(0x58, 0x02, 0b00000100, 400000);
  }
}
static bool micSetup() {
  static const uint8_t t[][2] = {
    {0x00,0xFF},{0x00,0x41},{0x01,0x1f},{0x06,0x00},{0x07,0x20},{0x08,0x10},
    {0x09,0x30},{0x0A,0x30},{0x20,0x0a},{0x21,0x2a},{0x22,0x0a},{0x23,0x2a},
    {0x02,0xC1},{0x04,0x01},{0x05,0x00},{0x11,0x60},{0x40,0x42},{0x41,0x70},
    {0x42,0x70},{0x43,0x1B},{0x44,0x1B},{0x45,0x00},{0x46,0x00},{0x47,0x00},
    {0x48,0x00},{0x49,0x00},{0x4A,0x00},{0x4B,0x00},{0x4C,0xFF},{0x01,0x14},
  };
  bool ok = true;
  for (auto& r : t) ok &= es7210(r[0], r[1]);
  return ok;
}

// ---- I2S -----------------------------------------------------------------
static bool i2sSetup() {
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  cc.dma_desc_num = 8; cc.dma_frame_num = 256; cc.auto_clear = true;
  if (i2s_new_channel(&cc, &txChan, &rxChan) != ESP_OK) return false;
  i2s_std_config_t sc = {};
  sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kRate);          // MCLK = 256 fs
  sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  sc.gpio_cfg.mclk = kMclk; sc.gpio_cfg.bclk = kBck; sc.gpio_cfg.ws = kWs;
  sc.gpio_cfg.dout = kDout; sc.gpio_cfg.din = kDin;
  if (i2s_channel_init_std_mode(txChan, &sc) != ESP_OK) return false;
  if (i2s_channel_init_std_mode(rxChan, &sc) != ESP_OK) return false;
  if (i2s_channel_enable(txChan) != ESP_OK) return false;
  if (i2s_channel_enable(rxChan) != ESP_OK) return false;
  return true;
}

static void txTask(void*) {
  static int16_t buf[256 * 2];
  float phase = 0;
  const float step = 2.0f * PI * 1000.0f / kRate;
  for (;;) {
    int amp = toneAmp;
    for (int i = 0; i < 256; ++i) {
      int16_t v = 0;
      if (amp) { v = (int16_t)(sinf(phase) * amp); phase += step; if (phase > 2 * PI) phase -= 2 * PI; }
      buf[2 * i] = v; buf[2 * i + 1] = v;
    }
    size_t done = 0;
    i2s_channel_write(txChan, buf, sizeof(buf), &done, portMAX_DELAY);
    ++txWrites; if (done != sizeof(buf)) ++txShort;
  }
}

// ---- measurement ---------------------------------------------------------
static bool capture(size_t frames) {
  static int16_t junk[512];
  size_t got = 0;
  for (int i = 0; i < 20; ++i) i2s_channel_read(rxChan, junk, sizeof(junk), &got, 100);  // flush ~0.3 s
  size_t want = frames * 4, have = 0;
  while (have < want) {
    if (i2s_channel_read(rxChan, (uint8_t*)cap + have, want - have, &got, 500) != ESP_OK) return false;
    have += got;
  }
  capFrames = frames;
  return true;
}

static void stats(const char* tag) {
  for (int ch = 0; ch < 2; ++ch) {
    double acc = 0, mean = 0; int peak = 0, clip = 0, zc = 0; int prev = 0;
    for (size_t i = 0; i < capFrames; ++i) mean += cap[2 * i + ch];
    mean /= capFrames;
    // Goertzel at 1 kHz
    const double w = 2.0 * PI * 1000.0 / kRate, coeff = 2.0 * cos(w);
    double s1 = 0, s2 = 0;
    for (size_t i = 0; i < capFrames; ++i) {
      int raw = cap[2 * i + ch];
      double v = raw - mean;
      acc += v * v;
      if (abs(raw) > peak) peak = abs(raw);
      if (abs(raw) >= 32700) ++clip;
      int sgn = v >= 0 ? 1 : -1;
      if (i && sgn != prev) ++zc;
      prev = sgn;
      double s0 = v + coeff * s1 - s2; s2 = s1; s1 = s0;
    }
    double rms = sqrt(acc / capFrames);
    double mag = sqrt(s1 * s1 + s2 * s2 - coeff * s1 * s2);
    double toneRms = mag / capFrames * sqrt(2.0);
    double rest = sqrt(fmax(0.0, rms * rms - toneRms * toneRms));
    Serial.printf("%s ch%d: rms %.1f  peak %d  clipped %d  zc/s %.0f  dc %.0f  1kHz %.1f  other %.1f\n",
                  tag, ch, rms, peak, clip, zc * (double)kRate / capFrames, mean, toneRms, rest);
  }
}

static void run(const char* tag, bool amp, int toneOn, float seconds) {
  ampEnable(amp);
  toneAmp = toneOn ? toneLevel : 0;
  delay(250);
  if (seconds >= 3) { M5.Display.fillScreen(TFT_DARKGREEN); M5.Display.setTextSize(4); M5.Display.setCursor(30, 100); M5.Display.print("SPEAK NOW"); }
  bool ok = capture((size_t)(kRate * seconds));
  if (seconds >= 3) { M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2); M5.Display.setCursor(8, 8); M5.Display.print("bench-duplex"); }
  toneAmp = 0;
  if (!ok) { Serial.printf("%s: capture FAILED\n", tag); return; }
  Serial.printf("%s (amp %d, tone %d):\n", tag, (int)amp, toneOn ? toneLevel : 0);
  stats(tag);
}

static void dumpWav() {
  if (!capFrames) { Serial.println("nothing captured"); return; }
  uint32_t dataBytes = capFrames * 2;
  uint8_t hdr[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,
                     0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a',0,0,0,0};
  uint32_t riff = 36 + dataBytes, rate = kRate, br = kRate * 2;
  memcpy(hdr + 4, &riff, 4); memcpy(hdr + 24, &rate, 4); memcpy(hdr + 28, &br, 4); memcpy(hdr + 40, &dataBytes, 4);
  Serial.println("WAVBEGIN");
  uint8_t raw[57 * 8]; unsigned char out[57 * 8 * 4 / 3 + 8]; size_t olen;
  size_t total = 44 + dataBytes, pos = 0;
  while (pos < total) {
    size_t n = 0;
    while (n < sizeof(raw) && pos < total) {
      if (pos < 44) raw[n++] = hdr[pos++];
      else { size_t i = pos - 44; int16_t v = cap[2 * (i / 2)]; raw[n++] = (i & 1) ? (uint8_t)(v >> 8) : (uint8_t)v; ++pos; }
    }
    mbedtls_base64_encode(out, sizeof(out), &olen, raw, n);
    Serial.write(out, olen); Serial.println();
    delay(2);
  }
  Serial.println("WAVEND");
}

void setup() {
  auto cfg = M5.config();
  cfg.internal_mic = false;
  cfg.internal_spk = false;
  M5.begin(cfg);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(300);
  M5.Display.setRotation(1); M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2);
  M5.Display.setCursor(8, 8); M5.Display.println("bench-duplex");
  cap = (int16_t*)heap_caps_malloc(kCapMax * 4, MALLOC_CAP_SPIRAM);
  bool i2sOk = i2sSetup();
  delay(50);                       // clocks running before the codecs are set up
  bool micOk = micSetup();
  ampEnable(false);
  xTaskCreatePinnedToCore(txTask, "tx", 4096, nullptr, 5, nullptr, 0);
  Serial.printf("bench-duplex ready: i2s %d mic %d cap %d\n", (int)i2sOk, (int)micOk, (int)(cap != nullptr));
  M5.Display.printf("i2s %d mic %d\n", (int)i2sOk, (int)micOk);
}

void loop() {
  M5.update();
  while (Serial.available()) {
    char ch = (char)Serial.read();
    switch (ch) {
      case '1': run("baseline", false, 0, 1); break;
      case '2': run("amp-silent", true, 0, 1); ampEnable(false); break;
      case '3': run("tone", true, 1, 1); ampEnable(false); break;
      case '4': run("speech", true, 0, 3); ampEnable(false); break;
      case '5': run("speech+tone", true, 1, 3); ampEnable(false); break;
      case 'a': toneLevel = 500; Serial.println("level 500"); break;
      case 'b': toneLevel = 2000; Serial.println("level 2000"); break;
      case 'c': toneLevel = 6000; Serial.println("level 6000"); break;
      case 'd': toneLevel = 16000; Serial.println("level 16000"); break;
      case 'x': es7210(0x43, 0x10); es7210(0x44, 0x10); Serial.println("mic gain 0 dB"); break;
      case 'y': es7210(0x43, 0x15); es7210(0x44, 0x15); Serial.println("mic gain 15 dB"); break;
      case 'z': es7210(0x43, 0x1B); es7210(0x44, 0x1B); Serial.println("mic gain 33 dB"); break;
      case 'D': dumpWav(); break;
      case 's': Serial.printf("tx writes %lu short %lu, heap int %u\n", (unsigned long)txWrites, (unsigned long)txShort,
                              (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL)); break;
      default: break;
    }
  }
  delay(5);
}
