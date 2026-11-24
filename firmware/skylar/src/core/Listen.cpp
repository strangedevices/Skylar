#include "Listen.h"
#include <M5Unified.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "sr/sky_sr.h"
#include "Log.h"
#include "Gimbal.h"
#include <SD.h>
#include <vector>
#include <esp_timer.h>
#include <stdarg.h>

namespace {
using namespace Listen;
constexpr int kRate = 16000;
constexpr size_t kChunk = 512;                   // 32 ms mic chunks
constexpr int kChunks = 440;                     // ~14 s ring: a whole window plus the model lag
int16_t* chunks[kChunks];
volatile int head = 0, tail = 0;
volatile uint32_t overruns = 0;
size_t chunkPos = 0;                              // read offset inside chunks[tail] (fill consumes 160 at a time)
// MultiNet7 needs ~33 ms per 32 ms of audio on core 1, so a real-time feed
// overflows the front end's ring and the model hears chopped audio. The feed
// is paced to ~22 frames/s of 512 (70 % real time); the deep ring absorbs the
// lag and the window keeps draining after the mic closes.
int64_t fillPaceUs = 14500;                       // per 160-sample frame (10 ms of audio)
int64_t lastFillUs = 0;
volatile bool draining = false;                   // mic closed, ring still being fed to the model
volatile bool drained = false;
volatile bool micRun = false, listening = false;
TaskHandle_t capTask = nullptr;
QueueHandle_t events = nullptr;
bool srReady = false;
int lastPhrase = -1;
float lvl = 0;
bool debugWav = true;                             // on while tuning: every window to /skylar/listen/win-NNN.wav
uint32_t openedAt = 0; bool cued = false; bool cueFlag = false;
File dbg; uint32_t dbgBytes = 0; int dbgIndex = 0; char dbgName[48] = {0};
int micGain = 4;                                  // M5Unified magnification: 16 overflows into full-scale garbage, 4 is clean
int fillGain = 2;
char replayPath[64] = {0};                       // when set, start() feeds this WAV instead of the mic
int replaySilenceMs = 1000;
bool padNoise = true;
bool noPause = false;                             // pause the SR feed between windows: a synthetic idle feed poisons the noise model; windows after the first work now that MultiNet is reset                                 // extra gain applied in fill() with 32-bit maths and clipping

struct Ev { Event ev; int cmd; int phrase; };

// Phrase rules learned the hard way: no one- or two-syllable phrases, and no two
// phrases that differ by one word ("start recording" / "stop recording", "hello
// there" / "louder" were being confused).
const sr_cmd_t kCommands[] = {
  {CMD_RECORD, "start recording"}, {CMD_RECORD, "record this"},
  {CMD_STOP, "stop talking"},
  {CMD_PHOTO, "take a photo"}, {CMD_PHOTO, "take a picture"},
  {CMD_LOOK_AT_ME, "look at me"},
  {CMD_LOOK_AROUND, "look around"}, {CMD_LOOK_AROUND, "have a look around"},
  {CMD_TIME, "what time is it"},
  {CMD_SLEEP, "go to sleep"}, {CMD_SLEEP, "good night skylar"},
  {CMD_LOUDER, "speak louder"}, {CMD_LOUDER, "speak up"}, {CMD_LOUDER, "volume up"},
  {CMD_QUIETER, "speak quieter"}, {CMD_QUIETER, "volume down"},
  {CMD_FACE, "show your face"},
  {CMD_LOG, "show the log"},
  {CMD_HELLO, "hello skylar"}, {CMD_HELLO, "hi skylar"}, {CMD_HELLO, "hey skylar"}, {CMD_HELLO, "hello there"},
  {CMD_DANCE, "dance for me"}, {CMD_DANCE, "lets dance"}, {CMD_DANCE, "start dancing"}, {CMD_DANCE, "do a dance"},
  {CMD_MUTE, "be quiet"}, {CMD_MUTE, "mute your voice"},
  {CMD_UNMUTE, "you can speak now"}, {CMD_UNMUTE, "talk to me again"},
  {CMD_PLAY, "play the recording"}, {CMD_PLAY, "play it back"},
  {CMD_SHOW_PHOTO, "show the last photo"}, {CMD_SHOW_PHOTO, "show the last picture"},
  {CMD_OPEN_CAMERA, "open the camera"},
  {CMD_OPEN_RECORDER, "open the recorder"},
  {CMD_OPEN_ARCHIVE, "open the archive"},
  {CMD_OPEN_SETTINGS, "open the settings"},
  {CMD_HELP, "show me help"}, {CMD_HELP, "what can you do"}, {CMD_HELP, "explain yourself"}, {CMD_HELP, "help me please"},
  {CMD_INTERVIEW, "start an interview"}, {CMD_INTERVIEW, "open the interview"},
  {CMD_HEAD_UP, "tilt your head up"}, {CMD_HEAD_UP, "look up a little"},
  {CMD_HEAD_DOWN, "tilt your head down"}, {CMD_HEAD_DOWN, "look down a little"},
  {CMD_HEAD_LEFT, "turn your head left"}, {CMD_HEAD_LEFT, "look to the left"},
  {CMD_HEAD_RIGHT, "turn your head right"}, {CMD_HEAD_RIGHT, "look to the right"},
  {CMD_OPEN_DANCE, "open the dance page"},
};
const char* kNames[CMD_COUNT] = {"record", "stop", "photo", "look at me", "look around", "time",
                                 "sleep", "louder", "quieter", "face", "log", "hello", "dance", "mute", "unmute", "play", "show photo", "camera", "recorder", "archive", "settings", "help", "interview", "head up", "head down", "head left", "head right", "dance page"};

void captureTask(void*) {
  int fill = 0;
  M5.Mic.record(chunks[0], kChunk, kRate, false);
  M5.Mic.record(chunks[1], kChunk, kRate, false);
  while (micRun) {
    while (micRun && M5.Mic.isRecording() >= 2) vTaskDelay(1);
    if (!micRun) break;
    // level for the UI
    int peak = 0; for (size_t i = 0; i < kChunk; ++i) { int a = abs(chunks[fill][i]); if (a > peak) peak = a; }
    lvl = lvl * 0.7f + (peak / 32768.0f) * 0.3f;
    if (dbg) { dbg.write((uint8_t*)chunks[fill], kChunk * 2); dbgBytes += kChunk * 2; }
    if ((fill + 2) % kChunks == tail) overruns++;      // the feed is behind: the oldest unread chunk gets overwritten
    head = (fill + 1) % kChunks;
    fill = (fill + 1) % kChunks;
    M5.Mic.record(chunks[(fill + 1) % kChunks], kChunk, kRate, false);
  }
  while (M5.Mic.isRecording()) vTaskDelay(1);
  capTask = nullptr;
  vTaskDelete(nullptr);
}

// Room-level noise (RMS ~40) instead of digital zeros: the front end needs a
// noise floor to call end-of-speech, otherwise it only reports at its timeout.
static void fillNoise(int16_t* b, size_t n) {
  static uint32_t s = 0x1234567;
  for (size_t i = 0; i < n; ++i) { s = s * 1664525u + 1013904223u; b[i] = (int16_t)(((s >> 16) & 0x7F) - 64); }
}

void replayTask(void*) {
  // Preload into PSRAM: streaming from the card ran at half speed behind the display's SPI pushes.
  int16_t* data = nullptr; size_t samples = 0, pos = 0;
  File f = SD.open(replayPath, FILE_READ);
  if (f) {
    size_t bytes = f.size() > 44 ? f.size() - 44 : 0;
    data = (int16_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    f.seek(44);
    if (data) samples = f.read((uint8_t*)data, bytes) / 2;
    f.close();
  }
  int silenceChunks = replaySilenceMs / 32;
  int fill = 0, trailing = 0;
  while (micRun) {
    int next = (fill + 1) % kChunks;
    if (next == tail) { vTaskDelay(1); continue; }            // ring full, wait for the feed
    auto pad = [&](int16_t* b) { if (padNoise) fillNoise(b, kChunk); else memset(b, 0, kChunk * 2); };
    if (silenceChunks > 0) { pad(chunks[fill]); silenceChunks--; }
    else if (data && pos + kChunk <= samples) { memcpy(chunks[fill], data + pos, kChunk * 2); pos += kChunk; }
    else { pad(chunks[fill]); if (++trailing > 30) { head = next; break; } }   // ~1 s of trailing noise, then end
    head = next; fill = next;
    vTaskDelay(pdMS_TO_TICKS(32));                             // real-time pace
  }
  if (data) free(data);
  capTask = nullptr;
  vTaskDelete(nullptr);
}

static void fillNoise(int16_t* b, size_t n);
// Called from the SR feed task: must deliver len bytes or fail. Returns failure
// when not listening so the feed task can see its pause bit.
esp_err_t fill(void*, void* out, size_t len, size_t* bytesRead, uint32_t) {
  int16_t* dst = (int16_t*)out;
  size_t need = len / 2, got = 0;
  uint32_t t0 = millis();
  if (fillPaceUs > 0) {
    int64_t nowUs = esp_timer_get_time();
    int64_t wait = lastFillUs + fillPaceUs - nowUs;
    if (wait > 0) { vTaskDelay(pdMS_TO_TICKS((wait + 999) / 1000)); nowUs = esp_timer_get_time(); }
    lastFillUs = nowUs;
  }
  if (!listening && noPause) {
    fillNoise(dst, need);
    vTaskDelay(pdMS_TO_TICKS(need / 16));          // real-time pace for 16 kHz
    *bytesRead = len;
    return ESP_OK;
  }
  while (got < need) {
    if (tail == head) {
      if (draining) { drained = true; *bytesRead = 0; return ESP_FAIL; }   // nothing left to process
      if (!listening || millis() - t0 > 300) { *bytesRead = 0; return ESP_FAIL; }
      vTaskDelay(1); continue;
    }
    // The front end asks for 160-sample frames; mic chunks are 512. Consume
    // chunks partially (chunkPos) instead of discarding the remainder, which
    // fed the model a third of the audio and made every live decode garbage.
    size_t n = std::min(need - got, kChunk - chunkPos);
    const int16_t* src = chunks[tail] + chunkPos;
    if (fillGain == 1) memcpy(dst + got, src, n * 2);
    else for (size_t i = 0; i < n; ++i) { int v = src[i] * fillGain; dst[got + i] = v > 32767 ? 32767 : (v < -32768 ? -32768 : v); }
    got += n; chunkPos += n;
    if (chunkPos >= kChunk) { chunkPos = 0; tail = (tail + 1) % kChunks; }
  }
  *bytesRead = got * 2;
  return ESP_OK;
}

void onEvent(void*, sr_event_t event, int command_id, int phrase_id) {
  Ev e{Event::None, command_id, phrase_id};
  if (event == SR_EVENT_COMMAND) e.ev = Event::Command;
  else if (event == SR_EVENT_TIMEOUT) e.ev = Event::Timeout;
  else return;
  xQueueSend(events, &e, 0);
}
}  // namespace

extern "C" void sky_sr_note(const char* fmt, ...) {
  char buf[200]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
  LOGF("%s", buf);
}

void Listen::begin() {
  for (int i = 0; i < kChunks; ++i) chunks[i] = (int16_t*)heap_caps_malloc(kChunk * 2, MALLOC_CAP_SPIRAM);
  events = xQueueCreate(8, sizeof(Ev));
  uint32_t t0 = millis(); size_t ps = ESP.getFreePsram(), in = ESP.getFreeHeap();
  esp_err_t e = sky_sr_start(fill, nullptr, SR_CHANNELS_MONO, SR_MODE_OFF, "M", kCommands, sizeof(kCommands) / sizeof(kCommands[0]), onEvent, nullptr);
  srReady = e == ESP_OK;
  if (srReady && !noPause) sky_sr_pause();
  // The reported probability shrinks with the size of the command set (0.57 with 9
  // phrases, 0.09 with 19 for the same audio), so the threshold is low. Listening
  // only happens in an attention window, which limits the cost of a false hit.
  if (srReady) sky_sr_set_threshold(0.015f);  // 54 phrases: scores are lower still
  LOGF("listen: sr %s in %lu ms, psram %u KB, heap %u KB", srReady ? "ready" : "FAILED", millis() - t0,
       (unsigned)((ps - ESP.getFreePsram()) / 1024), (unsigned)((in - ESP.getFreeHeap()) / 1024));
}

bool Listen::start() {
  if (!srReady) return false;
  if (listening) return true;
  if (replayPath[0]) {
    head = tail = 0; chunkPos = 0; micRun = true; listening = true; draining = drained = false; lastFillUs = 0;
    xTaskCreatePinnedToCore(replayTask, "listen-replay", 4096, nullptr, 10, &capTask, 0);
    if (!noPause) sky_sr_resume();
    sky_sr_set_mode(SR_MODE_COMMAND);
    LOGF("listen: replay %s (%d ms silence first)", replayPath, replaySilenceMs);
    return true;
  }
  // Servos off: their supply chirps into the mics. The cue beep comes from
  // update() about a second after the mic starts, once the front end has a
  // noise baseline (speech in the first second was being missed).
  Gimbal::setPowered(false);
  M5.Speaker.end();
  M5.Mic.end();
  auto mc = M5.Mic.config(); mc.sample_rate = kRate; mc.stereo = false; mc.magnification = micGain; M5.Mic.config(mc);
  if (debugWav) {
    SD.mkdir("/skylar"); SD.mkdir("/skylar/listen");
    snprintf(dbgName, sizeof dbgName, "/skylar/listen/win-%03d.wav", dbgIndex++);
    dbg = SD.open(dbgName, FILE_WRITE); if (dbg) { uint8_t h[44] = {0}; dbg.write(h, 44); dbgBytes = 0; }
  }
  if (!M5.Mic.begin()) { LOGF("listen: mic begin failed"); M5.Speaker.begin(); return false; }
  head = tail = 0; chunkPos = 0; micRun = true; listening = true; draining = drained = false; lastFillUs = 0;
  xTaskCreatePinnedToCore(captureTask, "listen-cap", 4096, nullptr, 10, &capTask, 0);
  if (!noPause) sky_sr_resume();
  sky_sr_set_mode(SR_MODE_COMMAND);
  openedAt = millis(); cued = false;
  overruns = 0;
  LOGF("listen: window open");
  return true;
}

void Listen::update(uint32_t now) {
  if (listening && !cued && !replayPath[0] && (int32_t)(millis() - openedAt) >= 900) {
    cued = true;
    // Short cue through the speaker is impossible while the mic owns the path
    // (half duplex), so the cue is visual: callers poll cueDue().
    cueFlag = true;
  }
}
bool Listen::cueDue() { bool c = cueFlag; cueFlag = false; return c; }
void Listen::setReplay(const char* path, int silenceMs) { strncpy(replayPath, path ? path : "", sizeof replayPath - 1); replaySilenceMs = silenceMs; LOGF("listen: replay set to '%s'", replayPath); }

void Listen::closeMic() {
  if (!listening || draining) return;
  draining = true; drained = (tail == head);
  micRun = false;
  while (capTask) delay(2);
  if (!replayPath[0]) {
    M5.Mic.end();
    if (dbg) {
      uint8_t h[44]; uint32_t d = dbgBytes;
      auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o+1] = v >> 8; h[o+2] = v >> 16; h[o+3] = v >> 24; };
      auto u16 = [&](int o, uint16_t v) { h[o] = v; h[o+1] = v >> 8; };
      memcpy(h, "RIFF", 4); u32(4, 36 + d); memcpy(h + 8, "WAVEfmt ", 8); u32(16, 16); u16(20, 1); u16(22, 1);
      u32(24, kRate); u32(28, kRate * 2); u16(32, 2); u16(34, 16); memcpy(h + 36, "data", 4); u32(40, d);
      dbg.seek(0); dbg.write(h, 44); dbg.close(); LOGF("listen: captured %s (%lu bytes)", dbgName, (unsigned long)d);
    }
  }
  LOGF("listen: mic closed, draining %d chunks", (int)((head + kChunks - tail) % kChunks));
}
bool Listen::isDrained() { return draining && drained; }

void Listen::stop() {
  if (!listening) return;
  closeMic();
  listening = false; draining = false;
  sky_sr_log_results();
  sky_sr_set_mode(SR_MODE_OFF);
  if (!noPause) sky_sr_pause();
  if (replayPath[0]) { lvl = 0; LOGF("listen: replay window closed"); return; }
  M5.Speaker.begin();
  Gimbal::setPowered(true);
  lvl = 0;
  LOGF("listen: window closed, %lu ring overruns", (unsigned long)overruns);
}

bool Listen::isListening() { return listening; }
void Listen::setDebugWav(bool on) { debugWav = on; LOGF("listen: debug wav %d", (int)on); }
void Listen::setMicGain(int g) { micGain = g; LOGF("listen: mic gain %d", g); }
void Listen::setExperiment(bool clean, bool noise) { sky_sr_set_clean_enabled(clean); padNoise = noise; LOGF("listen: experiment clean %d noise %d", (int)clean, (int)noise); }
void Listen::setNoPause(bool on) { noPause = on; if (on) sky_sr_resume(); else sky_sr_pause(); LOGF("listen: no-pause mode %d", (int)on); }
// Runtime command editing: a scratch list built over serial, applied with applyCommands().
static std::vector<sr_cmd_t> scratch;
void Listen::clearScratch() { scratch.clear(); LOGF("listen: scratch cleared"); }
void Listen::addScratch(int id, const char* phrase) { sr_cmd_t c{}; c.command_id = id; strncpy(c.str, phrase, sizeof c.str - 1); scratch.push_back(c); }
void Listen::applyCommands(bool defaults) {
  if (listening) stop();
  if (defaults) { sky_sr_set_commands(kCommands, sizeof(kCommands) / sizeof(kCommands[0])); LOGF("listen: default commands restored"); }
  else { sky_sr_set_commands(scratch.data(), scratch.size()); LOGF("listen: %d scratch commands applied", (int)scratch.size()); }
}
void Listen::setFillGain(int g) { fillGain = g; LOGF("listen: fill gain x%d", g); }
float Listen::level() { return lvl; }
int Listen::lastPhraseId() { return lastPhrase; }
const char* Listen::cmdName(int cmd) { return cmd >= 0 && cmd < CMD_COUNT ? kNames[cmd] : "?"; }

Listen::Event Listen::poll(int& cmd) {
  Ev e;
  if (!events || xQueueReceive(events, &e, 0) != pdTRUE) { cmd = CMD_NONE; return Event::None; }
  cmd = e.cmd; lastPhrase = e.phrase;
  return e.ev;
}
