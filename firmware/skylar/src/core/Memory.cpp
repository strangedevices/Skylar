#include "Memory.h"
#include <SD.h>
#include <ArduinoJson.h>
#include <time.h>
#include <stdarg.h>
#include <vector>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "freertos/idf_additions.h"
#include "Clock.h"
#include "Config.h"
#include "Log.h"
#include "Net.h"
#include "Settings.h"
#include "VoiceCache.h"

namespace {
constexpr char kDir[] = "/skylar/memory";
constexpr char kSessDir[] = "/skylar/memory/sessions";
constexpr char kProfile[] = "/skylar/memory/profile.txt";
constexpr char kProfileNew[] = "/skylar/memory/profile.new";
constexpr char kFacts[] = "/skylar/memory/facts.txt";
constexpr char kFactsNew[] = "/skylar/memory/facts.new";
constexpr int kMaxSessions = 1000;
constexpr size_t kTranscriptCap = 64 * 1024;       // one conversation's text, PSRAM
constexpr size_t kListCap = 96 * 1024;             // ElevenLabs' list of recent conversations, PSRAM, held only while fetching
constexpr size_t kSumCap = 1600;
constexpr uint32_t kFirstTryMs = 20000;            // the summary is written a little after the conversation ends
constexpr uint32_t kRetryMs = 30000;
constexpr int kTries = 6;                          // per boot
constexpr int kPlaceHours = 48;                    // "we are at ..." is believed for this long

enum : uint8_t { Pending, Summarised, GaveUp };
struct Session { char stamp[16]; uint8_t state; uint8_t tries; };   // stamp "20261126-211400", kept sorted oldest first
Session* sessions = nullptr;
int nSessions = 0;
int nFacts = 0;
bool ready = false;
constexpr char kSeenDir[] = "/skylar/memory/seen";
constexpr int kMaxSeen = 3000;
struct Seen { char stamp[16]; };            // the photo's own time, sorted oldest first
Seen* seenList = nullptr;
int nSeen = 0;

// ---- time ----
time_t epochOf(int y, int mo, int d, int h, int mi, int s) {
  struct tm t = {}; t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_sec = s; t.tm_isdst = -1;
  return mktime(&t);
}
bool splitStamp(const char* s, int f[6]) {       // file stamp or "YYYY-MM-DD HH:MM"
  if (sscanf(s, "%4d%2d%2d-%2d%2d%2d", &f[0], &f[1], &f[2], &f[3], &f[4], &f[5]) == 6 && f[0] >= 2024) return true;
  f[5] = 0;
  return sscanf(s, "%4d-%2d-%2d %2d:%2d", &f[0], &f[1], &f[2], &f[3], &f[4]) == 5 && f[0] >= 2024;
}
// Whole calendar days between then and now; -1 if either is unknown.
int daysAgo(const char* stamp) {
  int f[6]; auto dt = Clock::now();
  if (!dt.date.year || !splitStamp(stamp, f)) return -1;
  double d = difftime(epochOf(dt.date.year, dt.date.month, dt.date.date, 12, 0, 0), epochOf(f[0], f[1], f[2], 12, 0, 0)) / 86400.0;
  return d < 0 ? 0 : (int)(d + 0.5);
}
int hoursAgo(const char* stamp) {
  int f[6]; auto dt = Clock::now();
  if (!dt.date.year || !splitStamp(stamp, f)) return -1;
  double h = difftime(epochOf(dt.date.year, dt.date.month, dt.date.date, dt.time.hours, dt.time.minutes, 0), epochOf(f[0], f[1], f[2], f[3], f[4], 0)) / 3600.0;
  return h < 0 ? 0 : (int)h;
}
void whenText(const char* stamp, char* out, size_t n) {
  int f[6]; int d = daysAgo(stamp);
  if (!splitStamp(stamp, f)) { snprintf(out, n, "at an unknown time"); return; }
  if (d == 0) snprintf(out, n, "today at %02d:%02d", f[3], f[4]);
  else if (d == 1) snprintf(out, n, "yesterday at %02d:%02d", f[3], f[4]);
  else if (d > 1) snprintf(out, n, "%d days ago, on %04d-%02d-%02d", d, f[0], f[1], f[2]);
  else snprintf(out, n, "on %04d-%02d-%02d", f[0], f[1], f[2]);
}

// ---- text building ----
struct Out {
  char* p; size_t n; size_t k = 0;
  Out(char* p_, size_t n_) : p(p_), n(n_) { if (n) p[0] = 0; }
  size_t room() const { return k + 1 < n ? n - 1 - k : 0; }
  void add(const char* fmt, ...) {
    if (!room()) return;
    va_list ap; va_start(ap, fmt); int w = vsnprintf(p + k, n - k, fmt, ap); va_end(ap);
    if (w > 0) k = std::min(k + (size_t)w, n - 1);
  }
};
void tidy(char* s) { for (; *s; ++s) if ((uint8_t)*s < 32) *s = ' '; }

// ---- sessions on the card ----
void pathOf(const char* stamp, const char* ext, char* p, size_t n) { snprintf(p, n, "%s/%s.%s", kSessDir, stamp, ext); }
int findSession(const char* stamp) { for (int i = 0; i < nSessions; ++i) if (!strcmp(sessions[i].stamp, stamp)) return i; return -1; }
void addSession(const char* stamp, uint8_t state) {
  if (!sessions || strlen(stamp) != 15) return;
  int i = findSession(stamp);
  if (i >= 0) { if (state > sessions[i].state) sessions[i].state = state; return; }
  if (nSessions >= kMaxSessions) return;
  int at = nSessions;
  while (at > 0 && strcmp(sessions[at - 1].stamp, stamp) > 0) { sessions[at] = sessions[at - 1]; --at; }
  strcpy(sessions[at].stamp, stamp); sessions[at].state = state; sessions[at].tries = 0;
  ++nSessions;
}
void dropSession(int i) {
  char p[64];
  pathOf(sessions[i].stamp, "log", p, sizeof p); SD.remove(p);
  pathOf(sessions[i].stamp, "sum", p, sizeof p); SD.remove(p);
  for (int k = i; k < nSessions - 1; ++k) sessions[k] = sessions[k + 1];
  --nSessions;
}
void scan() {
  nSessions = 0;
  File d = SD.open(kSessDir);
  if (!d) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    const char* nm = f.name(); const char* slash = strrchr(nm, '/'); if (slash) nm = slash + 1;
    const char* dot = strrchr(nm, '.');
    if (!dot || dot - nm != 15) continue;
    char stamp[16]; memcpy(stamp, nm, 15); stamp[15] = 0;
    if (!strcmp(dot, ".log")) addSession(stamp, Pending);
    else if (!strcmp(dot, ".sum")) addSession(stamp, Summarised);
  }
  d.close();
}
// One "key value" line from the head of a session's transcript file.
bool headValue(const char* stamp, const char* key, char* out, size_t n) {
  char p[64]; pathOf(stamp, "log", p, sizeof p);
  File f = SD.open(p, FILE_READ);
  out[0] = 0;
  if (!f) return false;
  size_t kl = strlen(key);
  for (int i = 0; i < 4 && f.available(); ++i) {
    String l = f.readStringUntil('\n');
    if (l.startsWith(key) && l.length() > kl && l[kl] == ' ') { strncpy(out, l.c_str() + kl + 1, n - 1); out[n - 1] = 0; break; }
  }
  f.close();
  return out[0] != 0;
}
// Title and summary of a session. Without a summary yet, the opening of what was said stands in.
void readSummary(const char* stamp, char* title, size_t tn, char* sum, size_t sn) {
  title[0] = 0; sum[0] = 0;
  char p[64]; pathOf(stamp, "sum", p, sizeof p);
  File f = SD.open(p, FILE_READ);
  if (f) {
    String t = f.readStringUntil('\n'); strncpy(title, t.c_str(), tn - 1); title[tn - 1] = 0;
    size_t k = f.read((uint8_t*)sum, sn - 1); sum[k] = 0; f.close();
    tidy(sum); while (k && sum[k - 1] == ' ') sum[--k] = 0;
  }
  if (sum[0]) return;
  if (!title[0]) strncpy(title, "not summarised yet", tn - 1);
  pathOf(stamp, "log", p, sizeof p);
  f = SD.open(p, FILE_READ);
  if (!f) return;
  for (int i = 0; i < 3 && f.available(); ++i) f.readStringUntil('\n');   // id, start, secs
  Out o(sum, std::min<size_t>(sn, 320));
  o.add("It began: ");
  while (f.available() && o.room() > 4) { String l = f.readStringUntil('\n'); o.add("%s / ", l.c_str()); }
  f.close();
}

// ---- facts ----
struct Fact { String when, kind, text; };
// Every remembered line, oldest first. Only the last `keep` are returned when there are more.
std::vector<Fact> loadFacts(size_t keep = 400) {
  std::vector<Fact> v;
  File f = SD.open(kFacts, FILE_READ);
  if (!f) return v;
  while (f.available()) {
    String l = f.readStringUntil('\n'); l.trim();
    int a = l.indexOf('\t'), b = a < 0 ? -1 : l.indexOf('\t', a + 1);
    if (b < 0) continue;
    if (v.size() >= keep) v.erase(v.begin());
    v.push_back({l.substring(0, a), l.substring(a + 1, b), l.substring(b + 1)});
  }
  f.close();
  return v;
}
int countFacts() {
  int n = 0; File f = SD.open(kFacts, FILE_READ);
  if (!f) return 0;
  while (f.available()) { String l = f.readStringUntil('\n'); if (l.indexOf('\t') > 0) ++n; }
  f.close();
  return n;
}

// ---- the conversation in progress ----
char* tbuf = nullptr;
volatile size_t tLen = 0;
volatile int userLines = 0;
volatile bool inSession = false;
char sessId[72] = "";
m5::rtc_datetime_t sessStart;

// ---- summaries from ElevenLabs: the task does the network, the main loop the card ----
enum : uint8_t { JIdle, JRequested, JFound, JNotYet, JNone, JError };
volatile uint8_t job = JIdle;
volatile bool allowed = false;
char jobId[72] = "", jobTitle[96] = "";
char* jobSum = nullptr;
int jobIdx = -1;
uint32_t nextTry = 0;
File profOut;
uint32_t purgeArmedAt = 0;
size_t profBytes = 0;

void fetchSummary() {
  uint8_t result = JError;
  char* buf = (char*)heap_caps_malloc(kListCap, MALLOC_CAP_SPIRAM);
  if (!buf) { job = JError; return; }
  String url = String("https://api.elevenlabs.io/v1/convai/conversations?page_size=10&summary_mode=include&agent_id=") + config.elevenAgentId;
  esp_http_client_config_t hc = {};
  hc.url = url.c_str(); hc.crt_bundle_attach = esp_crt_bundle_attach; hc.timeout_ms = 15000; hc.buffer_size = 2048;
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  size_t got = 0; int status = 0; bool whole = false;
  if (h) {
    esp_http_client_set_header(h, "xi-api-key", config.elevenApiKey.c_str());
    if (esp_http_client_open(h, 0) == ESP_OK) {
      esp_http_client_fetch_headers(h);
      status = esp_http_client_get_status_code(h);
      while (allowed && got < kListCap - 1) {
        int n = esp_http_client_read(h, buf + got, std::min<size_t>(4096, kListCap - 1 - got));
        if (n < 0) break;
        if (n == 0) { whole = esp_http_client_is_complete_data_received(h); break; }
        got += n;
      }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
  }
  if (whole && status == 200) {
    buf[got] = 0;
    JsonDocument filter;
    JsonObject fc = filter["conversations"].add<JsonObject>();
    fc["conversation_id"] = true; fc["status"] = true; fc["transcript_summary"] = true; fc["call_summary_title"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, buf, got, DeserializationOption::Filter(filter))) {
      result = JNotYet;
      for (JsonObject c : doc["conversations"].as<JsonArray>()) {
        if (strcmp(c["conversation_id"] | "", jobId)) continue;
        const char* stat = c["status"] | "";
        const char* sum = c["transcript_summary"] | "";
        if (sum[0]) {
          strncpy(jobSum, sum, kSumCap - 1); jobSum[kSumCap - 1] = 0;
          strncpy(jobTitle, c["call_summary_title"] | "", sizeof jobTitle - 1); jobTitle[sizeof jobTitle - 1] = 0;
          result = JFound;
        } else if (!strcmp(stat, "done") || !strcmp(stat, "failed")) result = JNone;
        break;
      }
    } else LOGF("memory: the list of conversations was unreadable (%u bytes)", (unsigned)got);
  } else if (allowed) LOGF("memory: could not read conversations (HTTP %d, %u bytes)", status, (unsigned)got);
  heap_caps_free(buf);
  job = result;
}

void task(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    if (job != JRequested || !allowed || !Net::online() || VoiceCache::fetching()) continue;
    fetchSummary();
  }
}

void writeSummary(const char* stamp, const char* title, const char* sum) {
  char p[64]; pathOf(stamp, "sum", p, sizeof p);
  SD.remove(p);
  File f = SD.open(p, FILE_WRITE);
  if (!f) { LOGF("memory: cannot write %s", p); return; }
  f.printf("%s\n%s\n", title, sum);
  f.close();
}

// Serial writes never block (see main.cpp), so anything long is dropped unless
// it is fed in at the rate the USB port takes it.
void printLong(const char* s, size_t n) {
  while (n) {
    size_t k = std::min<size_t>(n, 64);
    for (int i = 0; i < 50 && (size_t)Serial.availableForWrite() < k; ++i) delay(2);
    Serial.write((const uint8_t*)s, k);
    s += k; n -= k;
  }
}
void printFile(const char* path) {
  File f = SD.open(path, FILE_READ);
  if (!f) { Serial.println("(nothing)"); return; }
  char b[256]; int n;
  while ((n = f.read((uint8_t*)b, sizeof b)) > 0) printLong(b, n);
  f.close();
  Serial.println();
}
int purgeCount(bool doIt) {
  int n = 0, keep = Settings::memoryDays();
  for (int i = nSessions - 1; i >= 0; --i) {
    if (daysAgo(sessions[i].stamp) <= keep) continue;     // unknown dates (-1) are never purged by age
    ++n;
    if (doIt) dropSession(i);
  }
  for (int i = nSeen - 1; i >= 0; --i) {
    if (daysAgo(seenList[i].stamp) <= keep) continue;
    ++n;
    if (doIt) { char p[64]; snprintf(p, sizeof p, "%s/%s.txt", kSeenDir, seenList[i].stamp); SD.remove(p); for (int k = i; k < nSeen - 1; ++k) seenList[k] = seenList[k + 1]; --nSeen; }
  }
  return n;
}
}  // namespace

void Memory::begin() {
  SD.mkdir(kDir); SD.mkdir(kSessDir); SD.mkdir(kSeenDir);
  File d = SD.open(kSessDir);
  if (!d) { LOGF("memory: no card, nothing will be remembered"); return; }
  d.close();
  sessions = (Session*)heap_caps_calloc(kMaxSessions, sizeof(Session), MALLOC_CAP_SPIRAM);
  jobSum = (char*)heap_caps_malloc(kSumCap, MALLOC_CAP_SPIRAM);
  if (!sessions || !jobSum) return;
  uint32_t t0 = millis();
  scan();
  seenList = (Seen*)heap_caps_calloc(kMaxSeen, sizeof(Seen), MALLOC_CAP_SPIRAM);
  if (seenList) {
    File sd = SD.open(kSeenDir);
    for (File f = sd ? sd.openNextFile() : File(); f; f = sd.openNextFile()) {
      const char* nm = f.name(); const char* slash = strrchr(nm, '/'); if (slash) nm = slash + 1;
      if (strlen(nm) != 19 || strcmp(nm + 15, ".txt") || nSeen >= kMaxSeen) continue;
      memcpy(seenList[nSeen].stamp, nm, 15); seenList[nSeen].stamp[15] = 0; ++nSeen;
    }
    if (sd) sd.close();
    std::sort(seenList, seenList + nSeen, [](const Seen& a, const Seen& b) { return strcmp(a.stamp, b.stamp) < 0; });
  }
  nFacts = countFacts();
  ready = true;
  nextTry = millis() + kFirstTryMs;
  LOGF("memory: %s (read in %lu ms)", statusText(), (unsigned long)(millis() - t0));
  // PSRAM stack, like the other network tasks: it never touches the card or flash.
  if (config.elevenApiKey.length() && config.elevenAgentId.length())
    xTaskCreatePinnedToCoreWithCaps(task, "memory", 10240, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM);
}

void Memory::setAllowed(bool on) { allowed = on; }

const char* Memory::statusText() {
  static char s[112];
  int pending = 0; for (int i = 0; i < nSessions; ++i) if (sessions[i].state == Pending) ++pending;
  snprintf(s, sizeof s, "%d conversations (%d without a summary), %d notes, %d things seen, profile %s, purge after %d days",
           nSessions, pending, nFacts, nSeen, SD.exists(kProfile) ? "present" : "not set", Settings::memoryDays());
  return s;
}

void Memory::update(uint32_t) {
  if (!ready) return;
  const uint32_t now = millis();
  if (job >= JFound) {
    uint8_t r = job;
    if (jobIdx >= 0 && jobIdx < nSessions) {
      Session& s = sessions[jobIdx];
      if (r == JFound) { writeSummary(s.stamp, jobTitle, jobSum); s.state = Summarised; LOGF("memory: summary saved, \"%.60s\"", jobTitle); nextTry = now + 3000; }
      else if (r == JNone) { writeSummary(s.stamp, "no summary", ""); s.state = Summarised; LOGF("memory: %s has no summary upstream", s.stamp); nextTry = now + 3000; }
      else {
        ++s.tries; nextTry = now + (r == JError ? 2 * kRetryMs : kRetryMs);
        if (s.tries >= kTries) {
          s.state = GaveUp;
          // Too old to still be in the recent list: stop asking on later boots as well.
          if (daysAgo(s.stamp) > 3) { writeSummary(s.stamp, "no summary", ""); s.state = Summarised; }
          LOGF("memory: no summary for %s yet, leaving it", s.stamp);
        }
      }
    }
    jobIdx = -1; job = JIdle;
    return;
  }
  if (job != JIdle || !allowed || !Net::online() || (int32_t)(now - nextTry) < 0) return;
  nextTry = now + 60000;
  for (int i = nSessions - 1; i >= 0; --i) {
    if (sessions[i].state != Pending) continue;
    if (!headValue(sessions[i].stamp, "id", jobId, sizeof jobId)) { sessions[i].state = GaveUp; continue; }
    jobIdx = i; job = JRequested;
    return;
  }
}

// ---- one conversation ----
void Memory::sessionBegin() {
  if (!ready) return;
  if (!tbuf) tbuf = (char*)heap_caps_malloc(kTranscriptCap, MALLOC_CAP_SPIRAM);
  tLen = 0; userLines = 0; sessId[0] = 0;
  sessStart = Clock::now();
  inSession = tbuf != nullptr;
}
void Memory::sessionId(const char* id) { if (inSession && id) { strncpy(sessId, id, sizeof sessId - 1); sessId[sizeof sessId - 1] = 0; } }
void Memory::line(const char* who, const char* text) {
  if (!inSession || !text || !text[0] || !strcmp(text, "...")) return;
  size_t wl = strlen(who), tl = strlen(text), at = tLen;
  if (at + wl + tl + 4 >= kTranscriptCap) return;
  memcpy(tbuf + at, who, wl); at += wl; tbuf[at++] = ':'; tbuf[at++] = ' ';
  for (size_t i = 0; i < tl; ++i) tbuf[at++] = (uint8_t)text[i] < 32 ? ' ' : text[i];
  tbuf[at++] = '\n';
  tLen = at;
  if (!strcmp(who, "you")) userLines = userLines + 1;
}
void Memory::sessionEnd(uint32_t seconds) {
  if (!inSession) return;
  inSession = false;
  if (userLines == 0) { LOGF("memory: conversation not kept, nobody spoke"); return; }
  char stamp[16];
  if (sessStart.date.year) snprintf(stamp, sizeof stamp, "%04d%02d%02d-%02d%02d%02d", sessStart.date.year, sessStart.date.month, sessStart.date.date, sessStart.time.hours, sessStart.time.minutes, sessStart.time.seconds);
  else snprintf(stamp, sizeof stamp, "00000000-%06lu", (unsigned long)((millis() / 1000) % 1000000));
  char p[64]; pathOf(stamp, "log", p, sizeof p);
  File f = SD.open(p, FILE_WRITE);
  if (!f) { LOGF("memory: cannot write %s", p); return; }
  f.printf("id %s\nstart %04d-%02d-%02d %02d:%02d\nsecs %lu\n", sessId, sessStart.date.year, sessStart.date.month, sessStart.date.date, sessStart.time.hours, sessStart.time.minutes, (unsigned long)seconds);
  f.write((const uint8_t*)tbuf, tLen);
  f.close();
  addSession(stamp, sessId[0] ? Pending : GaveUp);
  nextTry = millis() + kFirstTryMs;
  LOGF("memory: conversation kept as %s (%u bytes)", stamp, (unsigned)tLen);
}

// ---- facts ----
bool Memory::remember(const char* kind, const char* text) {
  if (!ready || !text || !text[0]) return false;
  char t[400]; strncpy(t, text, sizeof t - 1); t[sizeof t - 1] = 0; tidy(t);
  File f = SD.open(kFacts, FILE_APPEND);
  if (!f) { LOGF("memory: cannot write the notes file"); return false; }
  auto dt = Clock::now();
  f.printf("%04d-%02d-%02d %02d:%02d\t%s\t%s\n", dt.date.year, dt.date.month, dt.date.date, dt.time.hours, dt.time.minutes, kind, t);
  f.close();
  ++nFacts;
  LOGF("memory: remembered (%s) %.60s", kind, t);
  return true;
}

size_t Memory::context(char* out, size_t n) {
  Out o(out, n);
  if (!ready) return 0;
  o.add("What you remember, from your own memory card. ");
  File f = SD.open(kProfile, FILE_READ);
  if (f) {
    o.add("About the person you live with (they are not necessarily the person talking to you now, so use their name only once the speaker has said that is who they are): ");
    size_t stop = o.k + 900;
    while (f.available() && o.k < stop && o.room() > 8) {
      String l = f.readStringUntil('\n'); l.trim();
      if (!l.length() || l[0] == '#') continue;
      o.add("%s ", l.c_str());
    }
    f.close();
  }
  auto facts = loadFacts(60);
  const Fact* place = nullptr;
  for (auto it = facts.rbegin(); it != facts.rend(); ++it) if (it->kind == "place") { place = &*it; break; }
  if (place) {
    int h = hoursAgo(place->when.c_str());
    char w[48]; whenText(place->when.c_str(), w, sizeof w);
    if (h >= 0 && h <= kPlaceHours) o.add("Where you are: %s (you were told %s). ", place->text.c_str(), w);
  }
  bool any = false; size_t stop = o.k + 700;
  for (auto it = facts.rbegin(); it != facts.rend() && o.k < stop; ++it) {
    if (it->kind != "fact") continue;
    if (!any) { o.add("You were asked to remember: "); any = true; }
    o.add("%s (%.10s); ", it->text.c_str(), it->when.c_str());
  }
  if (any && o.k >= 2) { o.k -= 2; o.p[o.k] = 0; o.add(". "); }
  if (nSessions > 0) {
    const char* stamp = sessions[nSessions - 1].stamp;
    char title[96], sum[1000], w[48];
    readSummary(stamp, title, sizeof title, sum, sizeof sum); whenText(stamp, w, sizeof w);
    o.add("Your last conversation was %s (%s): %s ", w, title, sum);
  }
  if (nSeen > 0) {
    char w[48], d[400]; whenText(seenList[nSeen - 1].stamp, w, sizeof w);
    char p[64]; snprintf(p, sizeof p, "%s/%s.txt", kSeenDir, seenList[nSeen - 1].stamp);
    File sf = SD.open(p, FILE_READ);
    if (sf) { sf.readStringUntil('\n'); size_t k = sf.read((uint8_t*)d, sizeof d - 1); d[k] = 0; sf.close(); tidy(d); o.add("The last thing you saw through your camera, %s: %s ", w, d); }
  }
  o.add("Use the skylar_memory tool to keep something or to look up older conversations.");
  return o.k;
}

bool Memory::tool(const char* action, const char* text, int days, char* out, size_t n) {
  Out o(out, n);
  if (!ready) { o.add("the memory card is not available"); return false; }
  if (!strcmp(action, "remember") || !strcmp(action, "remember_place")) {
    if (!text || !text[0]) { o.add("say what to remember in the text field"); return false; }
    bool ok = remember(action[8] ? "place" : "fact", text);
    o.add(ok ? "remembered" : "could not write to the memory card");
    return ok;
  }
  if (!strcmp(action, "recall_notes")) {
    auto facts = loadFacts();
    if (facts.empty()) { o.add("nothing has been remembered yet"); return true; }
    for (auto it = facts.rbegin(); it != facts.rend() && o.room() > 40; ++it)
      o.add("%s%s (%.10s). ", it->kind == "place" ? "Place: " : "", it->text.c_str(), it->when.c_str());
    return true;
  }
  if (!strcmp(action, "recall_sessions")) {
    int shown = 0;
    for (int i = nSessions - 1; i >= 0 && o.room() > 200; --i) {
      if (days >= 0 && daysAgo(sessions[i].stamp) != days) continue;
      if (days < 0 && shown >= 5) break;
      char title[96], sum[640], w[48];
      readSummary(sessions[i].stamp, title, sizeof title, sum, sizeof sum); whenText(sessions[i].stamp, w, sizeof w);
      o.add("%s (%s): %s\n", w, title, sum);
      ++shown;
    }
    if (!shown) o.add(days >= 0 ? "no conversation is remembered from that day" : "no conversations are remembered yet");
    return true;
  }
  o.add("unknown memory action");
  return false;
}

// ---- serial console: M:<command> ----
void Memory::console(const String& a) {
  if (!ready) { Serial.println("memory: not available (no card)"); return; }
  auto val = [&](const char* key) { size_t k = strlen(key); return a.length() > k ? a.substring(k) : String(); };
  if (a.startsWith("+")) {                                   // one line of a profile being sent
    if (profOut) { profOut.println(a.substring(1)); profBytes += a.length(); }
    return;
  }
  Serial.println("--- memory ---");
  if (a == "list" || a == "") {
    Serial.println(statusText());
    for (int i = nSessions - 1, shown = 0; i >= 0 && shown < 60; --i, ++shown) {
      char title[96], sum[64], secs[12];
      readSummary(sessions[i].stamp, title, sizeof title, sum, sizeof sum);
      headValue(sessions[i].stamp, "secs", secs, sizeof secs);
      Serial.printf("%s  %4s s  %s\n", sessions[i].stamp, secs, title);
    }
  } else if (a.startsWith("show:")) {
    String s = val("show:"); char p[64];
    pathOf(s.c_str(), "sum", p, sizeof p); printFile(p);
    pathOf(s.c_str(), "log", p, sizeof p); printFile(p);
  } else if (a.startsWith("del:")) {
    int i = findSession(val("del:").c_str());
    if (i < 0) Serial.println("no such conversation");
    else { Serial.printf("deleted %s\n", sessions[i].stamp); dropSession(i); }
  } else if (a == "facts") {
    auto facts = loadFacts(); int k = 0;
    for (auto& f : facts) Serial.printf("%d  %s  %s  %s\n", ++k, f.when.c_str(), f.kind.c_str(), f.text.c_str());
    if (!k) Serial.println("(none)");
  } else if (a.startsWith("delfact:")) {
    int want = val("delfact:").toInt(); int k = 0; bool hit = false;
    File in = SD.open(kFacts, FILE_READ);
    SD.remove(kFactsNew);
    File out = SD.open(kFactsNew, FILE_WRITE);
    if (in && out) {
      while (in.available()) {
        String l = in.readStringUntil('\n'); l.trim();
        if (l.indexOf('\t') <= 0) continue;
        if (++k == want) { hit = true; Serial.printf("deleted: %s\n", l.c_str()); continue; }
        out.println(l);
      }
    }
    if (in) in.close();
    if (out) out.close();
    if (hit) { SD.remove(kFacts); SD.rename(kFactsNew, kFacts); nFacts = countFacts(); }
    else { SD.remove(kFactsNew); Serial.println("no such note"); }
  } else if (a.startsWith("note:")) { Serial.println(remember("fact", val("note:").c_str()) ? "remembered" : "failed");
  } else if (a.startsWith("place:")) { Serial.println(remember("place", val("place:").c_str()) ? "remembered" : "failed");
  } else if (a == "profile") { printFile(kProfile);
  } else if (a == "pbegin") {
    if (profOut) profOut.close();
    SD.remove(kProfileNew);
    profOut = SD.open(kProfileNew, FILE_WRITE);
    profBytes = 0; Serial.println(profOut ? "ready for lines" : "cannot write to the card");
  } else if (a == "pend") {
    if (!profOut) Serial.println("no profile was being sent");
    else {
      size_t bytes = profBytes; profOut.close();
      SD.remove(kProfile);
      bool ok = SD.rename(kProfileNew, kProfile);
      Serial.printf("profile %s, %u bytes\n", ok ? "saved" : "NOT saved", (unsigned)bytes);
      if (ok) LOGF("memory: profile replaced (%u bytes)", (unsigned)bytes);
    }
  } else if (a == "context") {
    static char* t = nullptr; if (!t) t = (char*)heap_caps_malloc(2400, MALLOC_CAP_SPIRAM);
    if (t) { size_t k = context(t, 2400); printLong(t, k); Serial.println(); }
  } else if (a.startsWith("days")) {
    String v = val("days:");
    if (v == "+") Settings::setMemoryDays(Settings::memoryDays() + 15);
    else if (v == "-") Settings::setMemoryDays(Settings::memoryDays() - 15);
    else if (v.length()) Settings::setMemoryDays(v.toInt());
    Serial.printf("a purge removes conversations older than %d days\n", Settings::memoryDays());
  } else if (a == "purge") {
    int n = purgeCount(false);
    Serial.printf("%d of %d conversations are older than %d days. Notes and the profile are never purged.\n", n, nSessions, Settings::memoryDays());
    if (n) { purgeArmedAt = millis(); Serial.println("send M:purge:yes within 30 seconds to delete them"); }
  } else if (a == "purge:yes") {
    if (!purgeArmedAt || millis() - purgeArmedAt > 30000) Serial.println("not confirmed: send M:purge first");
    else { int n = purgeCount(true); LOGF("memory: purged %d conversations older than %d days", n, Settings::memoryDays()); Serial.printf("deleted %d conversations\n", n); }
    purgeArmedAt = 0;
  } else if (a.startsWith("adopt:")) {                       // a conversation held without this card: keep a record and fetch its summary
    sessionBegin(); sessionId(val("adopt:").c_str()); line("you", "(adopted from the ElevenLabs record; what was said is not on the card)"); sessionEnd(0);
    Serial.println("record made; the summary will be fetched");
  } else if (a == "fetch") {
    for (int i = 0; i < nSessions; ++i) if (sessions[i].state == GaveUp) { sessions[i].state = Pending; sessions[i].tries = 0; }
    nextTry = millis();
    Serial.println("asking for missing summaries again");
  } else {
    Serial.println("list | show:<stamp> | del:<stamp> | facts | delfact:<n> | note:<text> | place:<text> | profile | pbegin, +<line>, pend | context | days[:+|:-|:<n>] | purge, purge:yes | fetch | adopt:<conversation id>");
  }
  Serial.println("--- end ---");
}

// ---- the Memory page ----
namespace {
struct BEntry { char key[16]; int16_t ref; bool note; };     // key sorts by time; ref = line number of a note
constexpr int kMaxBrowse = kMaxSessions + 400;
BEntry* bl = nullptr;
int nBrowse = 0;

bool deleteFactLine(int want) {
  int k = 0; bool hit = false;
  File in = SD.open(kFacts, FILE_READ);
  SD.remove(kFactsNew);
  File out = SD.open(kFactsNew, FILE_WRITE);
  if (in && out) {
    while (in.available()) {
      String l = in.readStringUntil('\n'); l.trim();
      if (l.indexOf('\t') <= 0) continue;
      if (++k == want) { hit = true; LOGF("memory: note deleted, %.50s", l.c_str()); continue; }
      out.println(l);
    }
  }
  if (in) in.close();
  if (out) out.close();
  if (hit) { SD.remove(kFacts); SD.rename(kFactsNew, kFacts); nFacts = countFacts(); }
  else SD.remove(kFactsNew);
  return hit;
}
}  // namespace

int Memory::browseRefresh() {
  nBrowse = 0;
  if (!ready) return 0;
  if (!bl) bl = (BEntry*)heap_caps_calloc(kMaxBrowse, sizeof(BEntry), MALLOC_CAP_SPIRAM);
  if (!bl) return 0;
  for (int i = 0; i < nSessions; ++i) { strcpy(bl[nBrowse].key, sessions[i].stamp); bl[nBrowse].ref = i; bl[nBrowse].note = false; ++nBrowse; }
  auto facts = loadFacts();
  int offset = countFacts() - (int)facts.size();
  for (int k = 0; k < (int)facts.size() && nBrowse < kMaxBrowse; ++k) {
    int f[6] = {0, 0, 0, 0, 0, 0};
    sscanf(facts[k].when.c_str(), "%4d-%2d-%2d %2d:%2d", &f[0], &f[1], &f[2], &f[3], &f[4]);
    snprintf(bl[nBrowse].key, sizeof bl[nBrowse].key, "%04d%02d%02d-%02d%02d59", f[0] % 10000, f[1] % 100, f[2] % 100, f[3] % 100, f[4] % 100);
    bl[nBrowse].ref = offset + k + 1; bl[nBrowse].note = true; ++nBrowse;
  }
  std::sort(bl, bl + nBrowse, [](const BEntry& a, const BEntry& b) { return strcmp(a.key, b.key) > 0; });
  return nBrowse;
}

bool Memory::browseItem(int i, Item& out) {
  if (i < 0 || i >= nBrowse) return false;
  memset(&out, 0, sizeof out);
  const BEntry& e = bl[i];
  out.note = e.note;
  strncpy(out.key, e.key, sizeof out.key - 1);
  if (e.note) {
    auto facts = loadFacts();
    int k = e.ref - 1 - (countFacts() - (int)facts.size());
    if (k < 0 || k >= (int)facts.size()) return false;
    whenText(facts[k].when.c_str(), out.when, sizeof out.when);
    strncpy(out.title, facts[k].kind == "place" ? "A place" : "A note", sizeof out.title - 1);
    strncpy(out.text, facts[k].text.c_str(), sizeof out.text - 1);
    return true;
  }
  whenText(e.key, out.when, sizeof out.when);
  readSummary(e.key, out.title, sizeof out.title, out.text, sizeof out.text);
  char secs[12]; headValue(e.key, "secs", secs, sizeof secs); out.seconds = atoi(secs);
  return true;
}

bool Memory::browseDelete(int i) {
  if (i < 0 || i >= nBrowse) return false;
  if (bl[i].note) return deleteFactLine(bl[i].ref);
  int s = findSession(bl[i].key);
  if (s < 0) return false;
  LOGF("memory: conversation %s deleted", sessions[s].stamp);
  dropSession(s);
  return true;
}

int Memory::purgeable() { return ready ? purgeCount(false) : 0; }
int Memory::purge() {
  if (!ready) return 0;
  int n = purgeCount(true);
  LOGF("memory: purged %d conversations older than %d days", n, Settings::memoryDays());
  return n;
}

// ---- things seen ----
namespace {
// A photo's own time from its file name (look_20261126_130533.jpg), else now.
void seenStamp(const char* photoPath, char* stamp) {
  const char* nm = strrchr(photoPath, '/'); nm = nm ? nm + 1 : photoPath;
  for (const char* p = nm; *p; ++p) {
    int digits = 0; while (isdigit((uint8_t)p[digits])) ++digits;
    if (digits == 8 && p[8] && isdigit((uint8_t)p[9])) {
      int t = 0; while (isdigit((uint8_t)p[9 + t])) ++t;
      if (t == 6) { memcpy(stamp, p, 8); stamp[8] = '-'; memcpy(stamp + 9, p + 9, 6); stamp[15] = 0; return; }
    }
    if (digits) p += digits - 1;
  }
  auto dt = Clock::now();
  snprintf(stamp, 16, "%04d%02d%02d-%02d%02d%02d", dt.date.year % 10000, dt.date.month % 100, dt.date.date % 100, dt.time.hours % 100, dt.time.minutes % 100, dt.time.seconds % 100);
}
bool readSeen(const char* stamp, char* out, size_t n) {
  char p[64]; snprintf(p, sizeof p, "%s/%s.txt", kSeenDir, stamp);
  File f = SD.open(p, FILE_READ);
  out[0] = 0;
  if (!f) return false;
  f.readStringUntil('\n');                                   // the photo's path
  size_t k = f.read((uint8_t*)out, n - 1); out[k] = 0; f.close();
  tidy(out); while (k && out[k - 1] == ' ') out[--k] = 0;
  return k > 0;
}
}  // namespace

void Memory::seen(const char* photoPath, const char* text) {
  if (!ready || !seenList || !text || !text[0]) return;
  char stamp[16]; seenStamp(photoPath, stamp);
  char p[64]; snprintf(p, sizeof p, "%s/%s.txt", kSeenDir, stamp);
  SD.remove(p);
  File f = SD.open(p, FILE_WRITE);
  if (!f) { LOGF("memory: cannot write %s", p); return; }
  f.printf("%s\n%s\n", photoPath, text);
  f.close();
  int at = 0; while (at < nSeen && strcmp(seenList[at].stamp, stamp) < 0) ++at;
  if (at < nSeen && !strcmp(seenList[at].stamp, stamp)) return;          // described again: same entry
  if (nSeen >= kMaxSeen) return;
  for (int k = nSeen; k > at; --k) seenList[k] = seenList[k - 1];
  strcpy(seenList[at].stamp, stamp); ++nSeen;
}

bool Memory::seenFor(const char* photoPath, char* out, size_t n) {
  if (!ready) { out[0] = 0; return false; }
  char stamp[16]; seenStamp(photoPath, stamp);
  return readSeen(stamp, out, n);
}

size_t Memory::recallSeen(int days, char* out, size_t n) {
  Out o(out, n);
  if (!ready) { o.add("the memory card is not available"); return o.k; }
  int shown = 0;
  for (int i = nSeen - 1; i >= 0 && o.room() > 120; --i) {
    if (days >= 0 && daysAgo(seenList[i].stamp) != days) continue;
    if (days < 0 && shown >= 6) break;
    char w[48], d[420];
    if (!readSeen(seenList[i].stamp, d, sizeof d)) continue;
    whenText(seenList[i].stamp, w, sizeof w);
    o.add("%s: %s\n", w, d);
    ++shown;
  }
  if (!shown) o.add(days >= 0 ? "nothing seen is remembered from that day" : "you have not looked at anything yet");
  return o.k;
}

bool Memory::fetching() { return job == JRequested; }

String Memory::profile() {
  String s;
  if (!ready) return s;
  File f = SD.open(kProfile, FILE_READ);
  if (!f) return s;
  while (f.available() && s.length() < 4000) { s += f.readStringUntil('\n'); s += '\n'; }
  f.close();
  return s;
}
bool Memory::setProfile(const char* text) {
  if (!ready || !text) return false;
  SD.remove(kProfileNew);
  File f = SD.open(kProfileNew, FILE_WRITE);
  if (!f) return false;
  size_t n = strlen(text);
  bool ok = f.write((const uint8_t*)text, n) == n;
  if (n && text[n - 1] != '\n') f.print("\n");
  f.close();
  if (!ok) { SD.remove(kProfileNew); return false; }
  SD.remove(kProfile);
  ok = SD.rename(kProfileNew, kProfile);
  if (ok) LOGF("memory: profile replaced (%u bytes)", (unsigned)n);
  return ok;
}
