#include "Scribe.h"
#include <SD.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "freertos/idf_additions.h"
#include "Config.h"
#include "Log.h"
#include "Net.h"

namespace {
constexpr char kUrl[] = "https://api.elevenlabs.io/v1/speech-to-text";
constexpr char kModel[] = "scribe_v3";
constexpr char kBoundary[] = "skylarScribeBoundary51c9";
constexpr size_t kPcmChunk = 32 * 1024;          // 16-bit PCM read from the card per main-loop pass
constexpr size_t kTextCap = 256 * 1024;          // the transcript: about 15 bytes a second of speech
constexpr uint32_t kMinBytes = 16000 * 2 * 2;    // two seconds of mono

Preferences prefs;
bool autoOn = true;

enum : uint8_t { Idle, Requested, Working, Done };
volatile uint8_t state = Idle;
volatile bool abortNow = false;
char wavPath[96] = "", failWhy[72] = "", lang[12] = "";
bool okResult = false, finished = false, finishedOk = false;
char finishedPath[96] = "";
int channels = 1;
uint32_t dataBytes = 0;                          // PCM bytes in the file
uint32_t startedAt = 0, uploadMs = 0, waitMs = 0, okCount = 0, failCount = 0;
float audioSecs = 0;
volatile uint32_t sentBytes = 0;

// file chunks: the main loop reads and converts, the task sends
enum : uint8_t { Want, Full, Eof, Quiet };
volatile uint8_t cState = Quiet;
uint8_t* cbuf = nullptr; volatile size_t cLen = 0;
File in; uint32_t readLeft = 0;

// the transcript being built by the task
char* text = nullptr; size_t textLen = 0;
char speaker[20] = ""; int speakers = 0; size_t firstLabelLen = 0;

uint8_t ulawOf(int s) {
  int sign = 0; if (s < 0) { s = -s; sign = 0x80; }
  if (s > 32635) s = 32635;
  s += 0x84;
  int exp = 7; for (int mask = 0x4000; !(s & mask) && exp > 0; mask >>= 1) --exp;
  return (uint8_t)~(sign | (exp << 4) | ((s >> (exp + 3)) & 0x0F));
}

void put(const char* s, size_t n) { if (textLen + n >= kTextCap) n = kTextCap - 1 - textLen; memcpy(text + textLen, s, n); textLen += n; text[textLen] = 0; }

// One word of the reply. A change of speaker starts a new paragraph with the time and who.
void word(JsonObject w) {
  const char* type = w["type"] | "";
  const char* t = w["text"] | "";
  const char* who = w["speaker_id"] | "";
  if (!type[0]) return;
  if (strcmp(type, "spacing") && who[0] && strcmp(who, speaker)) {
    strncpy(speaker, who, sizeof speaker - 1);
    int n = atoi(who + (strncmp(who, "speaker_", 8) ? 0 : 8));
    int secs = (int)(w["start"] | 0.0f);
    char label[48];
    snprintf(label, sizeof label, "[%02d:%02d] Speaker %d: ", secs / 60, secs % 60, n + 1);
    while (textLen && text[textLen - 1] == ' ') text[--textLen] = 0;
    if (textLen) put("\n\n", 2); else firstLabelLen = strlen(label);
    put(label, strlen(label));
    if (n + 1 > speakers) speakers = n + 1;
    if (!strcmp(type, "spacing")) return;
  }
  if (!strcmp(type, "spacing") && (textLen == 0 || text[textLen - 1] == ' ' || text[textLen - 1] == '\n')) return;
  put(t, strlen(t));
}

// The reply can be a megabyte of JSON for a long recording, nearly all of it
// per-word timing. It is never held: each word object is picked out as the
// bytes arrive (root object, "words" array, word object = depth 3).
struct Parser {
  int depth = 0; bool inStr = false, esc = false, capturing = false;
  char cap[1200]; size_t capLen = 0;
  char head[260]; size_t headLen = 0;
  char tail[200]; size_t tailLen = 0;
  void feed(const char* p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      char c = p[i];
      if (headLen < sizeof head - 1) head[headLen++] = c;
      if (tailLen == sizeof tail - 1) { memmove(tail, tail + 1, tailLen - 1); --tailLen; }
      tail[tailLen++] = c;
      if (capturing && capLen < sizeof cap - 1) cap[capLen++] = c;
      if (inStr) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') inStr = false; continue; }
      if (c == '"') inStr = true;
      else if (c == '{' || c == '[') { ++depth; if (c == '{' && depth == 3 && !capturing) { capturing = true; cap[0] = c; capLen = 1; } }
      else if (c == '}' || c == ']') {
        if (c == '}' && depth == 3 && capturing) {
          cap[capLen] = 0; capturing = false;
          JsonDocument d;
          if (capLen < sizeof cap - 1 && !deserializeJson(d, cap, capLen)) word(d.as<JsonObject>());
        }
        --depth;
      }
    }
    head[headLen] = 0; tail[tailLen] = 0;
  }
};

bool writeAll(esp_http_client_handle_t h, const char* p, int n) {
  while (n > 0) { if (abortNow) return false; int w = esp_http_client_write(h, p, std::min(n, 4096)); if (w <= 0) return false; p += w; n -= w; }
  return true;
}

void fail(const char* why) { strncpy(failWhy, why, sizeof failWhy - 1); failWhy[sizeof failWhy - 1] = 0; okResult = false; }

// Everything this holds is released when it returns (the task itself never does).
void run() {
  const uint32_t ulawBytes = dataBytes / (2 * channels);      // always sent as mono
  String pre;
  auto field = [&](const char* name, const char* value) { pre += "--"; pre += kBoundary; pre += "\r\nContent-Disposition: form-data; name=\""; pre += name; pre += "\"\r\n\r\n"; pre += value; pre += "\r\n"; };
  field("model_id", kModel);
  // Speakers are told apart by voice. An interview's two channels are not sent as two: the
  // microphones are a few centimetres apart, both hear both people, and Scribe's
  // one-speaker-per-channel mode returned every word twice.
  field("diarize", "true");
  pre += "--"; pre += kBoundary; pre += "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\nContent-Type: audio/wav\r\n\r\n";
  char tail[48]; int tl = snprintf(tail, sizeof tail, "\r\n--%s--\r\n", kBoundary);
  // WAV header for mu-law: format 7, 8 bits a sample, 16 kHz, one channel.
  uint8_t hd[44]; memset(hd, 0, sizeof hd);
  auto u32 = [&](int at, uint32_t v) { hd[at] = v; hd[at + 1] = v >> 8; hd[at + 2] = v >> 16; hd[at + 3] = v >> 24; };
  auto u16 = [&](int at, uint16_t v) { hd[at] = v; hd[at + 1] = v >> 8; };
  memcpy(hd, "RIFF", 4); u32(4, 36 + ulawBytes); memcpy(hd + 8, "WAVEfmt ", 8);
  u32(16, 16); u16(20, 7); u16(22, 1); u32(24, 16000); u32(28, 16000); u16(32, 1); u16(34, 8);
  memcpy(hd + 36, "data", 4); u32(40, ulawBytes);
  char ctype[80]; snprintf(ctype, sizeof ctype, "multipart/form-data; boundary=%s", kBoundary);

  esp_http_client_config_t hc = {};
  hc.url = kUrl; hc.crt_bundle_attach = esp_crt_bundle_attach; hc.timeout_ms = 120000; hc.method = HTTP_METHOD_POST; hc.buffer_size = 4096;
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  if (!h) { fail("no memory for the connection"); return; }
  esp_http_client_set_header(h, "xi-api-key", config.elevenApiKey.c_str());
  esp_http_client_set_header(h, "Content-Type", ctype);
  uint32_t t0 = millis();
  if (esp_http_client_open(h, pre.length() + 44 + ulawBytes + tl) != ESP_OK) fail("could not connect");
  else {
    bool sent = writeAll(h, pre.c_str(), pre.length()) && writeAll(h, (const char*)hd, 44);
    while (sent) {
      cState = Want;
      uint32_t w0 = millis();
      while (cState == Want && !abortNow && millis() - w0 < 15000) vTaskDelay(pdMS_TO_TICKS(2));
      if (abortNow || cState == Want) { sent = false; break; }
      if (cLen && !writeAll(h, (const char*)cbuf, (int)cLen)) { sent = false; break; }
      sentBytes = sentBytes + cLen;
      if (cState == Eof) break;
    }
    cState = Quiet;
    if (sent) sent = writeAll(h, tail, tl);
    uploadMs = millis() - t0;
    if (!sent) fail(abortNow ? "interrupted" : "the upload stalled");
    else {
      uint32_t t1 = millis();
      int64_t hdr = esp_http_client_fetch_headers(h);
      int status = esp_http_client_get_status_code(h);
      waitMs = millis() - t1;
      if (hdr < 0 && status <= 0) fail("no reply from the transcriber");
      else {
        static Parser* ps = nullptr;
        if (!ps) ps = (Parser*)heap_caps_malloc(sizeof(Parser), MALLOC_CAP_SPIRAM);
        *ps = Parser();
        static char* rd = nullptr; if (!rd) rd = (char*)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
        for (;;) {
          if (abortNow) break;
          int n = esp_http_client_read(h, rd, 4096);
          if (n <= 0) break;
          if (status == 200) ps->feed(rd, n);
          else { size_t k = std::min<size_t>(n, sizeof ps->head - 1 - ps->headLen); memcpy(ps->head + ps->headLen, rd, k); ps->headLen += k; ps->head[ps->headLen] = 0; }
        }
        if (abortNow) fail("interrupted");
        else if (status != 200) { for (char* c = ps->head; *c; ++c) if ((uint8_t)*c < 32) *c = ' '; LOGF("scribe: HTTP %d %.70s", status, ps->head); char w[72]; snprintf(w, sizeof w, "refused (HTTP %d)", status); fail(w); }
        else {
          const char* l = strstr(ps->head, "\"language_code\":\"");
          lang[0] = 0; if (l) { l += 17; size_t k = 0; while (l[k] && l[k] != '"' && k < sizeof lang - 1) { lang[k] = l[k]; ++k; } lang[k] = 0; }
          const char* d = strstr(ps->tail, "\"audio_duration_secs\":");
          audioSecs = d ? atof(d + 22) : dataBytes / (32000.0f * channels);
          // One speaker throughout: the label on the first line says nothing, so it goes.
          if (speakers <= 1 && firstLabelLen && textLen >= firstLabelLen) { memmove(text, text + firstLabelLen, textLen - firstLabelLen + 1); textLen -= firstLabelLen; }
          while (textLen && (text[textLen - 1] == ' ' || text[textLen - 1] == '\n')) text[--textLen] = 0;
          okResult = true;
        }
      }
    }
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
}

void task(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(100));
    if (state != Requested) continue;
    state = Working;
    run();
    state = Done;
  }
}
}  // namespace

void Scribe::begin() {
  prefs.begin("skylar", false);
  autoOn = prefs.getBool("scribeAuto", true);
  // PSRAM stack, like the other network tasks: it never touches the card or flash.
  xTaskCreatePinnedToCoreWithCaps(task, "scribe", 12288, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM);
  LOGF("scribe: %s", statusText());
}

bool Scribe::configured() { return config.elevenApiKey.length() > 0; }
bool Scribe::busy() { return state != Idle; }
bool Scribe::automatic() { return autoOn; }
void Scribe::setAutomatic(bool on) { if (on != autoOn) { autoOn = on; prefs.putBool("scribeAuto", on); } LOGF("scribe: new recordings %s transcribed by themselves", on ? "are" : "are not"); }
const char* Scribe::current() { return state == Idle ? "" : wavPath; }
float Scribe::progress() { return dataBytes ? std::min(1.0f, sentBytes / (dataBytes / (2.0f * channels))) : 0; }

void Scribe::transcriptPath(const char* wav, char* out, size_t n) {
  strncpy(out, wav, n - 1); out[n - 1] = 0;
  char* slash = strrchr(out, '/');
  if (slash && !strcmp(slash, "/audio.wav")) { if ((size_t)(slash - out) + 16 < n) strcpy(slash, "/transcript.txt"); return; }
  char* dot = strrchr(out, '.');
  if (dot && (size_t)(dot - out) + 5 < n) strcpy(dot, ".txt");
}
bool Scribe::hasTranscript(const char* wav) { char p[112]; transcriptPath(wav, p, sizeof p); return SD.exists(p); }

const char* Scribe::statusText() {
  static char s[120];
  if (state != Idle) snprintf(s, sizeof s, "transcribing %.40s, %d%% sent", wavPath, (int)(progress() * 100));
  else snprintf(s, sizeof s, "%s, new recordings %s, %lu done, %lu failed, last: sent in %lu ms, text after %lu ms", configured() ? "ready" : "no API key",
                autoOn ? "automatic" : "on request", (unsigned long)okCount, (unsigned long)failCount, (unsigned long)uploadMs, (unsigned long)waitMs);
  return s;
}

bool Scribe::start(const char* wav) {
  if (state != Idle || !configured() || !Net::online()) return false;
  File f = SD.open(wav, FILE_READ);
  if (!f) { LOGF("scribe: no recording at %s", wav); return false; }
  uint8_t h[44];
  if (f.read(h, 44) != 44 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { f.close(); LOGF("scribe: %s is not a WAV file", wav); return false; }
  int ch = h[22] | (h[23] << 8), bits = h[34] | (h[35] << 8);
  uint32_t rate = h[24] | (h[25] << 8) | (h[26] << 16) | ((uint32_t)h[27] << 24);
  uint32_t bytes = f.size() - 44;
  if ((ch != 1 && ch != 2) || bits != 16 || rate != 16000 || bytes < kMinBytes * ch) { f.close(); LOGF("scribe: %s cannot be sent (%d ch, %d bit, %lu Hz, %lu bytes)", wav, ch, bits, (unsigned long)rate, (unsigned long)bytes); return false; }
  if (!cbuf) cbuf = (uint8_t*)heap_caps_malloc(kPcmChunk, MALLOC_CAP_SPIRAM);
  if (!text) text = (char*)heap_caps_malloc(kTextCap, MALLOC_CAP_SPIRAM);
  if (!cbuf || !text) { f.close(); return false; }
  in = f; readLeft = bytes & ~(uint32_t)(ch * 2 - 1);
  channels = ch; dataBytes = readLeft; sentBytes = 0;
  textLen = 0; text[0] = 0; speaker[0] = 0; speakers = 0; firstLabelLen = 0;
  strncpy(wavPath, wav, sizeof wavPath - 1); wavPath[sizeof wavPath - 1] = 0;
  failWhy[0] = 0; okResult = false; abortNow = false; cState = Quiet;
  startedAt = millis();
  state = Requested;
  LOGF("scribe: sending %s (%.0f s%s, %lu KB as mu-law)", wav, bytes / (32000.0f * ch), ch == 2 ? " stereo, mixed to mono" : "", (unsigned long)(bytes / (2048 * ch)));
  return true;
}

void Scribe::cancel(const char* why) { if (state != Idle && !abortNow) { abortNow = true; LOGF("scribe: stopping (%s)", why ? why : ""); } }

bool Scribe::poll(bool& ok, char* path, size_t n) {
  if (!finished) return false;
  finished = false; ok = finishedOk;
  strncpy(path, finishedPath, n - 1); path[n - 1] = 0;
  return true;
}

void Scribe::update(uint32_t) {
  if (state == Idle) return;
  // The task asks for the next piece of the file: read it here (the card belongs to the main loop) and turn it into mu-law.
  if (cState == Want && in) {
    size_t want = std::min<uint32_t>(kPcmChunk, readLeft);
    size_t got = want ? in.read(cbuf, want) : 0;
    got -= got % (2 * channels);
    const int16_t* s = (const int16_t*)cbuf;
    size_t frames = got / (2 * channels);
    if (channels == 2) for (size_t i = 0; i < frames; ++i) cbuf[i] = ulawOf(((int)s[2 * i] + (int)s[2 * i + 1]) / 2);   // the two microphones mixed to one
    else for (size_t i = 0; i < frames; ++i) cbuf[i] = ulawOf(s[i]);
    readLeft -= std::min<uint32_t>(readLeft, got);
    cLen = frames;
    cState = (readLeft == 0 || got == 0) ? Eof : Full;
  }
  if (state != Done) return;
  if (in) in.close();
  uint32_t total = millis() - startedAt;
  if (okResult) {
    char p[112]; transcriptPath(wavPath, p, sizeof p);
    SD.remove(p);
    File out = SD.open(p, FILE_WRITE);
    if (!out) { okResult = false; fail("cannot write the transcript"); }
    else {
      out.printf("Transcript by ElevenLabs Scribe (%s). Language %s, %d:%02d of audio%s.\n\n", kModel, lang[0] ? lang : "?", (int)audioSecs / 60, (int)audioSecs % 60,
                 speakers > 1 ? ", speakers told apart by voice" : "");
      for (size_t at = 0; at < textLen; at += 4096) out.write((const uint8_t*)text + at, std::min<size_t>(4096, textLen - at));
      out.print("\n");
      out.close();
      ++okCount;
      LOGF("scribe: done in %lu s (sent %lu KB in %lu ms, %lu KB/s; text after %lu ms): %u characters, %d speaker(s)", (unsigned long)(total / 1000), (unsigned long)(dataBytes / (2048 * channels)),
           (unsigned long)uploadMs, (unsigned long)(uploadMs ? dataBytes / (2 * channels) / uploadMs * 1000 / 1024 : 0), (unsigned long)waitMs, (unsigned)textLen, speakers);
    }
  }
  if (!okResult) { ++failCount; LOGF("scribe: failed after %lu s: %s", (unsigned long)(total / 1000), failWhy); }
  finished = true; finishedOk = okResult;
  strncpy(finishedPath, wavPath, sizeof finishedPath - 1);
  state = Idle;
}
