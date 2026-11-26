#include "VoiceCache.h"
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
constexpr int kMax = 256;                          // phrases tracked
constexpr size_t kBufCap = 480 * 1024;             // 15 s of speech, PSRAM, held only while fetching
constexpr size_t kWriteSlice = 16 * 1024;          // card write per main-loop pass
constexpr int kMaxFailures = 3;                    // consecutive failures before fetching stops for this boot
enum : uint8_t { Unknown, Missing, Cached, Failed, Fetching, Ready };

struct Entry { char* text; uint32_t hash; volatile uint8_t state; };
Entry* entries = nullptr;                          // PSRAM, allocated on first use
volatile int count = 0;
int nCached = 0;

Preferences prefs;
char voiceId[48] = "", modelId[48] = "";           // changed only by the main loop
char newVoice[48] = "", newModel[48] = "";         // task -> main
volatile bool voicePosted = false;                 // task has put a voice in newVoice
volatile bool voiceChecked = false;                // the agent's voice has been read this boot
volatile bool allowed = false;
volatile bool busy = false;                        // a connection is open
volatile bool disabled = false;
volatile int failures = 0;

uint8_t* buf = nullptr;                            // one downloaded phrase
volatile size_t bufLen = 0;
volatile int readyIdx = -1;                        // entry whose audio is in buf, waiting for the card
size_t written = 0;
File out;
char lastProblem[64] = "";

uint32_t fnv(const char* s, uint32_t h = 2166136261u) { for (; *s; ++s) { h ^= (uint8_t)*s; h *= 16777619u; } return h; }
void pathFor(const Entry& e, char* p, size_t n) {
  uint32_t h = fnv(e.text, fnv("|", fnv(modelId, fnv("|", fnv(voiceId)))));
  snprintf(p, n, "/skylar/voice/%08lx.pcm", (unsigned long)h);
}

// ---- task: everything that touches the network ----
bool httpsRequest(const char* url, const char* body, uint8_t* dst, size_t cap, size_t& got, int& status) {
  esp_http_client_config_t hc = {};
  hc.url = url; hc.crt_bundle_attach = esp_crt_bundle_attach; hc.timeout_ms = 15000;
  hc.method = body ? HTTP_METHOD_POST : HTTP_METHOD_GET; hc.buffer_size = 2048;
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  if (!h) return false;
  esp_http_client_set_header(h, "xi-api-key", config.elevenApiKey.c_str());
  if (body) esp_http_client_set_header(h, "Content-Type", "application/json");
  bool ok = false; got = 0; status = 0;
  busy = true;
  int bodyLen = body ? strlen(body) : 0;
  if (allowed && esp_http_client_open(h, bodyLen) == ESP_OK) {
    if (!body || esp_http_client_write(h, body, bodyLen) == bodyLen) {
      esp_http_client_fetch_headers(h);
      status = esp_http_client_get_status_code(h);
      ok = true;
      while (allowed) {                            // an agent conversation needs the memory: stop at once
        if (got >= cap) { ok = false; break; }
        int n = esp_http_client_read(h, (char*)dst + got, std::min<size_t>(4096, cap - got));
        if (n < 0) { ok = false; break; }
        if (n == 0) { if (esp_http_client_is_complete_data_received(h)) break; ok = false; break; }
        got += n;
      }
      if (!allowed) ok = false;
    }
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  busy = false;
  return ok;
}

// The voice the agent speaks with, so the fixed phrases match it.
void learnVoice() {
  String url = String("https://api.elevenlabs.io/v1/convai/agents/") + config.elevenAgentId;
  size_t got = 0; int status = 0;
  if (!httpsRequest(url.c_str(), nullptr, buf, kBufCap - 1, got, status) || status != 200) {
    if (allowed) { LOGF("voice: could not read the agent (HTTP %d)", status); failures = failures + 1; }
    return;
  }
  buf[got] = 0;
  JsonDocument filter; filter["conversation_config"]["tts"]["voice_id"] = true; filter["conversation_config"]["tts"]["model_id"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, (const char*)buf, got, DeserializationOption::Filter(filter))) { LOGF("voice: agent settings unreadable"); failures = failures + 1; return; }
  const char* v = doc["conversation_config"]["tts"]["voice_id"] | "";
  const char* m = doc["conversation_config"]["tts"]["model_id"] | "";
  if (!v[0]) { LOGF("voice: the agent has no voice set"); failures = failures + 1; return; }
  strncpy(newVoice, v, sizeof newVoice - 1); strncpy(newModel, m, sizeof newModel - 1);
  voicePosted = true;
  while (voicePosted) vTaskDelay(pdMS_TO_TICKS(50));      // the main loop adopts it
  voiceChecked = true; failures = 0;
}

void fetchOne(int idx) {
  Entry& e = entries[idx];
  String url = String("https://api.elevenlabs.io/v1/text-to-speech/") + voiceId + "?output_format=pcm_16000";
  JsonDocument d; d["text"] = e.text; if (modelId[0]) d["model_id"] = modelId;
  String body; serializeJson(d, body);
  size_t got = 0; int status = 0;
  bool ok = httpsRequest(url.c_str(), body.c_str(), buf, kBufCap, got, status);
  if (!allowed) { e.state = Missing; return; }           // interrupted, not a failure
  if (!ok || status != 200 || got < 1600) {
    char msg[100] = ""; if (got && status != 200) { size_t n = std::min<size_t>(got, sizeof msg - 1); memcpy(msg, buf, n); msg[n] = 0; for (char* c = msg; *c; ++c) if (*c < 32) *c = ' '; }
    LOGF("voice: fetch failed, HTTP %d, %u bytes %s", status, (unsigned)got, msg);
    snprintf(lastProblem, sizeof lastProblem, "HTTP %d", status);
    e.state = Failed; failures = failures + 1;
    return;
  }
  failures = 0;
  bufLen = got & ~(size_t)1;
  e.state = Ready; readyIdx = idx;
}

void task(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1500));
    if (readyIdx >= 0 || voicePosted) continue;                    // the main loop still needs the buffer
    if (disabled || !allowed || !Net::online()) { if (buf) { heap_caps_free(buf); buf = nullptr; } continue; }   // not fetching now: hand the buffer back
    if (failures >= kMaxFailures) { disabled = true; LOGF("voice: fetching stopped after %d failures (%s)", (int)failures, lastProblem); continue; }
    int pick = -1;
    for (int i = 0; i < count; ++i) if (entries[i].state == Missing) { pick = i; break; }
    bool work = !voiceChecked || pick >= 0;
    if (!work) { if (buf) { heap_caps_free(buf); buf = nullptr; } continue; }    // nothing to fetch: give the buffer back
    if (!buf) buf = (uint8_t*)heap_caps_malloc(kBufCap, MALLOC_CAP_SPIRAM);
    if (!buf) continue;
    if (!voiceChecked) { learnVoice(); continue; }
    entries[pick].state = Fetching;
    fetchOne(pick);
  }
}
}  // namespace

void VoiceCache::begin() {
  prefs.begin("skylar", false);
  prefs.getString("ttsVoice", voiceId, sizeof voiceId);
  prefs.getString("ttsModel", modelId, sizeof modelId);
  SD.mkdir("/skylar/voice");
  if (!config.elevenApiKey.length() || !config.elevenAgentId.length()) { disabled = true; LOGF("voice: cache is read-only (no key or agent in the config)"); return; }
  // PSRAM stack, like the agent task: this task never writes to flash or the card.
  xTaskCreatePinnedToCoreWithCaps(task, "voice", 10240, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM);
  LOGF("voice: cache ready, voice %s", voiceId[0] ? "remembered" : "not known yet");
}

void VoiceCache::want(const char* text) {
  if (!entries) entries = (Entry*)heap_caps_calloc(kMax, sizeof(Entry), MALLOC_CAP_SPIRAM);
  if (!entries || !text || !text[0] || strlen(text) > 200) return;
  uint32_t h = fnv(text);
  for (int i = 0; i < count; ++i) if (entries[i].hash == h && !strcmp(entries[i].text, text)) return;
  if (count >= kMax) return;
  size_t n = strlen(text) + 1;
  char* copy = (char*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  if (!copy) return;
  memcpy(copy, text, n);
  entries[count].text = copy; entries[count].hash = h; entries[count].state = Unknown;
  count = count + 1;
}

bool VoiceCache::find(const char* text, char* path, size_t n) {
  if (!voiceId[0]) return false;
  uint32_t h = fnv(text);
  for (int i = 0; i < count; ++i) if (entries[i].hash == h && !strcmp(entries[i].text, text)) {
    pathFor(entries[i], path, n);
    // Not looked at yet (just after boot, or a phrase first spoken this boot): look now,
    // so a phrase already on the card never falls back to the local voice.
    if (entries[i].state == Unknown) {
      File f = SD.open(path, FILE_READ);
      bool have = f && f.size() >= 1600;
      if (f) f.close();
      entries[i].state = have ? Cached : Missing;
      if (have) ++nCached;
    }
    return entries[i].state == Cached;
  }
  return false;
}

void VoiceCache::setAllowed(bool on) { allowed = on; }
bool VoiceCache::fetching() { return busy; }
int VoiceCache::known() { return count; }
int VoiceCache::cached() { return nCached; }
const char* VoiceCache::statusText() {
  static char s[80];
  snprintf(s, sizeof s, "%d of %d phrases cached%s%s", nCached, (int)count, !voiceId[0] ? ", voice not known yet" : "", disabled ? ", fetching off" : "");
  return s;
}

void VoiceCache::update(uint32_t) {
  // A voice read from the agent: adopt it. A changed voice means different file names.
  if (voicePosted) {
    if (strcmp(newVoice, voiceId) || strcmp(newModel, modelId)) {
      strcpy(voiceId, newVoice); strcpy(modelId, newModel);
      prefs.putString("ttsVoice", voiceId); prefs.putString("ttsModel", modelId);
      for (int i = 0; i < count; ++i) entries[i].state = Unknown;
      nCached = 0;
      LOGF("voice: using the agent's voice (model %s); cache will be checked again", modelId);
    }
    voicePosted = false;
  }
  // A downloaded phrase: write it to the card a slice at a time.
  if (readyIdx >= 0) {
    Entry& e = entries[readyIdx];
    char p[48]; pathFor(e, p, sizeof p);
    if (!out) { SD.remove(p); out = SD.open(p, FILE_WRITE); written = 0; if (!out) { LOGF("voice: cannot write %s", p); e.state = Failed; readyIdx = -1; return; } }
    size_t n = std::min(kWriteSlice, (size_t)bufLen - written);
    if (out.write(buf + written, n) != n) { out.close(); SD.remove(p); LOGF("voice: card write failed"); e.state = Failed; readyIdx = -1; return; }
    written += n;
    if (written >= bufLen) {
      out.close();
      e.state = Cached; ++nCached;
      LOGF("voice: cached \"%.40s\" %.1f s (%d of %d)", e.text, bufLen / 32000.0f, nCached, (int)count);
      readyIdx = -1;
    }
    return;
  }
  // Otherwise look for one phrase whose file has not been checked yet.
  if (!voiceId[0]) return;
  static int scan = 0;
  for (int k = 0; k < count; ++k) {
    int i = (scan + k) % count;
    if (entries[i].state != Unknown) continue;
    char p[48]; pathFor(entries[i], p, sizeof p);
    File f = SD.open(p, FILE_READ);
    bool have = f && f.size() >= 1600;
    if (f) f.close();
    entries[i].state = have ? Cached : Missing;
    if (have) ++nCached;
    scan = i + 1;
    break;
  }
}
