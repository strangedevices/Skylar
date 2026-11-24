#include "Recorder.h"
#include "Clock.h"
#include <M5Unified.h>
#include <SD.h>
#include "Log.h"
#include "Camera.h"
#include "Gimbal.h"
#include "Archive.h"
#include "Listen.h"
#include "Sound.h"
#include "Settings.h"

namespace {
bool recStereo = false;                          // interleaved L/R when true
float lvlL = 0, lvlR = 0;
const char* sessionSuffix = "";
using Recorder::State;
State st = State::Idle;
constexpr size_t kChunk = 1024;                 // samples per mic chunk (64 ms)
constexpr int kChunks = 24;
constexpr size_t kPlayChunk = 4096;             // samples per playback chunk (256 ms) so UI stalls do not underrun                     // ~1.5 s of ring buffer between capture and SD
int16_t* chunks[kChunks];
volatile int capHead = 0, capTail = 0;         // capture task writes head, main loop reads tail
volatile bool capRun = false;
TaskHandle_t capTask = nullptr;
volatile uint32_t capDropped = 0;

// Capture task: keeps two chunks queued on the mic at all times and advances
// the ring. Runs on core 0 so display and SD work on core 1 cannot starve it.
void captureTask(void*) {
  int fill = 0;                                   // index being recorded into
  M5.Mic.record(chunks[0], kChunk, Recorder::kRate, recStereo);
  M5.Mic.record(chunks[1], kChunk, Recorder::kRate, recStereo);
  while (capRun) {
    // wait until the oldest queued chunk is done (queue depth drops to 1)
    while (capRun && M5.Mic.isRecording() >= 2) vTaskDelay(1);
    if (!capRun) break;
    int next = (fill + 2) % kChunks;
    if (next == capTail) { capDropped++; }         // ring full: overwrite oldest unread
    capHead = (fill + 1) % kChunks;
    fill = (fill + 1) % kChunks;
    M5.Mic.record(chunks[(fill + 1) % kChunks], kChunk, Recorder::kRate, recStereo);
  }
  while (M5.Mic.isRecording()) vTaskDelay(1);
  capTask = nullptr;
  vTaskDelete(nullptr);
}
File wav;
uint32_t startedAt = 0, bytesWritten = 0;
float lvl = 0;
int playVolume = 200;
// Diagnostic: capture into PSRAM only and write the file at stop (isolates SD write noise).
bool ramOnly = false;
int16_t* ramBuf = nullptr; uint32_t ramSamples = 0;
constexpr uint32_t kRamMax = 16000 * 60;         // 60 s
char session[64] = {0};
char lastPath[96] = {0};
int grabEvery = 0, grabs = 0;
uint32_t lastGrab = 0;
// playback
File playFile;
int16_t* playBuf[2];
int playIdx = 0;
uint32_t playBytesLeft = 0;
int playChannels = 1;
uint32_t playRate = 16000;
float playGain = 1.0f;

// Scan the data chunk for its peak so playback can be normalised to ~75% full scale.
float scanPeakGain(File& f, uint32_t dataBytes) {
  uint32_t pos = f.position();
  int16_t* buf = playBuf[0];
  int peak = 0; uint32_t left = dataBytes;
  while (left > 0) {
    size_t got = f.read((uint8_t*)buf, std::min<uint32_t>(kPlayChunk * 2, left));
    if (got == 0) break;
    for (size_t i = 0; i < got / 2; ++i) { int a = abs(buf[i]); if (a > peak) peak = a; }
    left -= got;
  }
  f.seek(pos);
  if (peak < 200) return 1.0f;                      // silence: leave alone
  float g = 24000.0f / peak;
  return g > 8.0f ? 8.0f : g;                       // more than x8 mostly amplifies the noise floor
}

void writeWavHeader(File& f, uint32_t dataBytes) {
  uint8_t h[44];
  auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o+1] = v >> 8; h[o+2] = v >> 16; h[o+3] = v >> 24; };
  auto u16 = [&](int o, uint16_t v) { h[o] = v; h[o+1] = v >> 8; };
  memcpy(h, "RIFF", 4); u32(4, 36 + dataBytes); memcpy(h + 8, "WAVEfmt ", 8);
  const int ch = recStereo ? 2 : 1;
  u32(16, 16); u16(20, 1); u16(22, ch); u32(24, Recorder::kRate); u32(28, Recorder::kRate * 2 * ch);
  u16(32, 2 * ch); u16(34, 16); memcpy(h + 36, "data", 4); u32(40, dataBytes);
  f.seek(0); f.write(h, 44);
}

float peakOf(const int16_t* b, size_t n) {
  int mx = 0; for (size_t i = 0; i < n; ++i) { int v = abs(b[i]); if (v > mx) mx = v; }
  return mx / 32768.0f;
}

void makeSessionPath() {
  auto dt = Clock::now();
  char day[16], tm[40];
  if (dt.date.year >= 2024) {
    snprintf(day, sizeof day, "%04d-%02d-%02d", dt.date.year, dt.date.month, dt.date.date);
    snprintf(tm, sizeof tm, "%02d%02d%02d", dt.time.hours, dt.time.minutes, dt.time.seconds);
  } else {
    strcpy(day, "undated");
    snprintf(tm, sizeof tm, "up%06lu", (unsigned long)(millis() / 1000));
  }
  strncat(tm, sessionSuffix, sizeof tm - strlen(tm) - 1);
  SD.mkdir("/skylar/recordings");
  char d[40]; snprintf(d, sizeof d, "/skylar/recordings/%s", day); SD.mkdir(d);
  // Uptime-based names repeat across reboots; pick the first free suffix.
  for (int n = 0; n < 100; ++n) {
    if (n == 0) snprintf(session, sizeof session, "/skylar/recordings/%s/%s", day, tm);
    else snprintf(session, sizeof session, "/skylar/recordings/%s/%s-%d", day, tm, n);
    if (!SD.exists(session)) break;
  }
  SD.mkdir(session);
}

bool parseWav(File& f, uint32_t& dataBytes) {
  uint8_t h[12]; if (f.read(h, 12) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
  // walk chunks
  while (f.available()) {
    uint8_t ch[8]; if (f.read(ch, 8) != 8) return false;
    uint32_t sz = ch[4] | (ch[5] << 8) | (ch[6] << 16) | ((uint32_t)ch[7] << 24);
    if (!memcmp(ch, "fmt ", 4)) {
      uint8_t fmt[16]; if (f.read(fmt, 16) != 16) return false;
      playChannels = fmt[2] | (fmt[3] << 8);
      playRate = fmt[4] | (fmt[5] << 8) | (fmt[6] << 16) | ((uint32_t)fmt[7] << 24);
      int bits = fmt[14] | (fmt[15] << 8);
      if (bits != 16) return false;
      if (sz > 16) f.seek(f.position() + sz - 16);
    } else if (!memcmp(ch, "data", 4)) { dataBytes = sz; return true; }
    else f.seek(f.position() + sz);
  }
  return false;
}
}  // namespace

void Recorder::begin() {
  for (int i = 0; i < kChunks; ++i) chunks[i] = (int16_t*)heap_caps_malloc(kChunk * 2, MALLOC_CAP_SPIRAM);
  for (int i = 0; i < 2; ++i) playBuf[i] = (int16_t*)heap_caps_malloc(kPlayChunk * 4, MALLOC_CAP_SPIRAM);
  auto mc = M5.Mic.config(); mc.sample_rate = kRate; mc.stereo = false; M5.Mic.config(mc);
  // Mic and speaker share the I2S clock pins on the CoreS3; running both through
  // M5Unified corrupts the mic data (bench 16 Nov). The mic is only begun while
  // recording and the speaker is restored afterwards.
}

Recorder::State Recorder::state() { return st; }
float Recorder::level() { return lvl; }
uint32_t Recorder::elapsedMs() { return st == State::Idle ? 0 : millis() - startedAt; }
const char* Recorder::sessionPath() { return session; }
const char* Recorder::lastWav() { return lastPath; }
int Recorder::grabInterval() { return grabEvery; }
void Recorder::setPlayVolume(int v) { playVolume = v; }
void Recorder::setRamOnly(bool on) { ramOnly = on; LOGF("recorder: ram-only capture %d", (int)on); }
void Recorder::setGrabInterval(int s) { grabEvery = s; LOGF("recorder: grab every %d s", s); }
int Recorder::grabCount() { return grabs; }

void Recorder::newSession(const char* suffix) { sessionSuffix = suffix ? suffix : ""; makeSessionPath(); grabs = 0; }
float Recorder::levelLeft() { return lvlL; }
float Recorder::levelRight() { return lvlR; }

bool Recorder::startRecording(bool stereo, bool keepSession) {
  if (st != State::Idle) return false;
  recStereo = stereo; lvlL = lvlR = 0;
  if (!keepSession) { sessionSuffix = ""; makeSessionPath(); }
  char p[96]; snprintf(p, sizeof p, "%s/audio.wav", session);
  wav = SD.open(p, FILE_WRITE);
  if (!wav) { LOGF("recorder: error opening %s", p); return false; }
  writeWavHeader(wav, 0);
  bytesWritten = 0; grabs = 0; lastGrab = millis();
  strncpy(lastPath, p, sizeof lastPath - 1);
  // Powered but idle servos put a periodic ~5 kHz chirp into the mic path
  // (bench 16 Nov: gone with servo power off). The head is parked while recording.
  Listen::stop();
  Gimbal::setPowered(false);
  M5.Speaker.end();
  M5.Mic.end();
  { auto mc = M5.Mic.config(); mc.sample_rate = kRate; mc.stereo = recStereo; mc.input_channel = recStereo ? m5::input_stereo : m5::input_only_right; mc.magnification = Settings::micGain(); M5.Mic.config(mc); }
  if (!M5.Mic.begin()) { LOGF("recorder: mic begin failed"); wav.close(); M5.Speaker.begin(); return false; }
  startedAt = millis();
  st = State::Recording;
  capHead = capTail = 0; capDropped = 0; capRun = true; ramSamples = 0;
  if (ramOnly && !ramBuf) ramBuf = (int16_t*)heap_caps_malloc(kRamMax * 2, MALLOC_CAP_SPIRAM);
  xTaskCreatePinnedToCore(captureTask, "mic-cap", 4096, nullptr, 10, &capTask, 0);
  LOGF("recorder: recording %s", p);
  return true;
}

void Recorder::stopRecording() {
  if (st != State::Recording) return;
  capRun = false;
  while (capTask) delay(2);
  Recorder::update(millis());                      // drain what is left in the ring
  if (ramOnly) { wav.write((uint8_t*)ramBuf, ramSamples * 2); }
  writeWavHeader(wav, bytesWritten);
  wav.close();
  M5.Mic.end();
  M5.Speaker.begin();
  Gimbal::setPowered(true);
  st = State::Idle; lvl = 0;
  LOGF("recorder: stopped, %.1f s%s, %d grabs, %lu dropped chunks", bytesWritten / (float)(kRate * 2 * (recStereo ? 2 : 1)), recStereo ? " stereo" : "", grabs, (unsigned long)capDropped);
}

void Recorder::grabNow() {
  const char* dir = session[0] && st == State::Recording ? session : "/skylar/images";
  if (!session[0] || st != State::Recording) SD.mkdir("/skylar/images");
  char p[96];
  if (st == State::Recording) snprintf(p, sizeof p, "%s/grab_%03d.jpg", dir, grabs);
  else snprintf(p, sizeof p, "%s/img_%lu.jpg", dir, (unsigned long)millis());
  Sound::shutter();
  if (Camera::saveJpeg(p)) { ++grabs; LOGF("recorder: grab %s", p); }
  else LOGF("recorder: grab failed");
}

bool Recorder::play(const char* path) {
  if (st != State::Idle) return false;
  playFile = SD.open(path, FILE_READ);
  if (!playFile) { LOGF("recorder: cannot open %s", path); return false; }
  if (!parseWav(playFile, playBytesLeft)) { LOGF("recorder: bad wav %s", path); playFile.close(); return false; }
  playGain = scanPeakGain(playFile, playBytesLeft);
  st = State::Playing; startedAt = millis(); playIdx = 0;
  M5.Speaker.setVolume(Settings::volume());
  LOGF("recorder: playing %s (%lu bytes, %d ch, %lu Hz, gain x%.1f)", path, (unsigned long)playBytesLeft, playChannels, (unsigned long)playRate, playGain);
  return true;
}

bool Recorder::playLast() {
  if (!lastPath[0]) {
    // Nothing recorded since boot: fall back to the newest session on the card.
    Archive::rescan();
    for (const auto& it : Archive::items())
      if (it.kind == Archive::Kind::Recording && it.bytes > 44) {
        snprintf(lastPath, sizeof lastPath, "%s/audio.wav", it.path);
        break;
      }
  }
  return lastPath[0] ? play(lastPath) : false;
}

void Recorder::stopPlayback() {
  if (st != State::Playing) return;
  M5.Speaker.stop();
  playFile.close();
  st = State::Idle; lvl = 0;
  LOGF("recorder: playback stopped");
}

void Recorder::update(uint32_t now) {
  if (st == State::Recording) {
    // Drain finished chunks from the ring to the SD card (main thread owns the SPI bus).
    while (capTail != capHead) {
      int16_t* done = chunks[capTail];
      if (ramOnly) { if (ramSamples + kChunk <= kRamMax) { memcpy(ramBuf + ramSamples, done, kChunk * 2); ramSamples += kChunk; } }
      else wav.write((uint8_t*)done, kChunk * 2);
      bytesWritten += kChunk * 2;
      lvl = lvl * 0.7f + peakOf(done, kChunk) * 0.3f;
      if (recStereo) { int pl = 0, pr = 0; for (size_t i = 0; i + 1 < kChunk; i += 2) { int a = abs(done[i]), b = abs(done[i + 1]); if (a > pl) pl = a; if (b > pr) pr = b; } lvlL = lvlL * 0.7f + (pl / 32768.0f) * 0.3f; lvlR = lvlR * 0.7f + (pr / 32768.0f) * 0.3f; }
      capTail = (capTail + 1) % kChunks;
    }
    if (grabEvery > 0 && now - lastGrab >= (uint32_t)grabEvery * 1000) { lastGrab = now; grabNow(); }
  } else if (st == State::Playing) {
    // Keep two chunks queued on the speaker.
    while (playBytesLeft > 0 && M5.Speaker.isPlaying(0) < 2) {
      size_t want = std::min<uint32_t>(kPlayChunk * 2 * playChannels, playBytesLeft);
      size_t got = playFile.read((uint8_t*)playBuf[playIdx], want);
      if (got == 0) { playBytesLeft = 0; break; }
      playBytesLeft -= got;
      size_t samples = got / 2;
      if (playGain != 1.0f) for (size_t i = 0; i < samples; ++i) {
        int v = (int)(playBuf[playIdx][i] * playGain);
        playBuf[playIdx][i] = v > 32767 ? 32767 : (v < -32768 ? -32768 : v);
      }
      lvl = lvl * 0.7f + peakOf(playBuf[playIdx], samples) * 0.3f;
      if (!M5.Speaker.playRaw(playBuf[playIdx], samples / playChannels, playRate, playChannels == 2, 1, 0)) LOGF("recorder: playRaw refused");
      playIdx ^= 1;
    }
    if (playBytesLeft == 0 && !M5.Speaker.isPlaying(0)) {
      playFile.close(); st = State::Idle; lvl = 0;
      LOGF("recorder: playback done");
    }
  }
}
