#include "Web.h"
#include <M5Unified.h>
#include <WiFi.h>
#include <WebServer.h>
#include <SD.h>
#include <ArduinoJson.h>
#include <functional>
#include "esp_random.h"
#include "../ui/Shell.h"
#include "Agent.h"
#include "Archive.h"
#include "Config.h"
#include "Dance.h"
#include "Eyes.h"
#include "Gimbal.h"
#include "Log.h"
#include "Memory.h"
#include "Net.h"
#include "Personality.h"
#include "Recorder.h"
#include "Scribe.h"
#include "Settings.h"
#include "VoiceCache.h"

extern const uint8_t pageStart[] asm("_binary_skylar_web_html_start");
extern const uint8_t pageEnd[] asm("_binary_skylar_web_html_end");

namespace {
using Arg = std::function<String(const char*)>;
constexpr size_t kFileSlice = 256 * 1024;      // most of a file sent for one request: the main loop waits while it goes
Shell* shell = nullptr;
WebServer* server = nullptr;
char tok[20] = "", address[80] = "";
bool started = false;
uint32_t requests = 0;

// A path the page may read: photos, recordings and their transcripts, nothing else on the card.
bool allowed(const String& p) {
  if (p.indexOf("..") >= 0 || p.indexOf('\\') >= 0) return false;
  return p.startsWith("/skylar/images/") || p.startsWith("/skylar/recordings/");
}

void info(JsonDocument& d) {
  d["name"] = config.deviceName;
  d["build"] = __DATE__ " " __TIME__;
  d["online"] = Net::online();
  d["battery"] = (int)M5.Power.getBatteryLevel();
  d["usb"] = Personality::onUsbPower();
  d["volume"] = Settings::volume();
  d["locked"] = Settings::locked();
  d["agent"] = Agent::stateName();
  d["recording"] = Recorder::state() == Recorder::State::Recording;
  d["yaw"] = Gimbal::yaw(); d["pitch"] = Gimbal::pitch(); d["rest"] = Gimbal::pitchHome();
  if (!shell) return;
  d["app"] = shell->currentIndex();
  JsonArray apps = d["apps"].to<JsonArray>();
  for (int i = 0; i < shell->count(); ++i) apps.add(shell->at(i)->name());
  // The current screen's own four buttons, as it labels them right now.
  JsonObject b = d["buttons"].to<JsonObject>();
  Screen* s = shell->current();
  auto label = [&](Side side, int idx) { const char* l = s ? s->button(side, idx).label : nullptr; return l ? l : ""; };
  b["l1"] = label(Side::Left, 1); b["l2"] = label(Side::Left, 2); b["r1"] = label(Side::Right, 1); b["r2"] = label(Side::Right, 2);
}

int archiveIndex(const String& path) {
  const auto& items = Archive::items();
  for (int i = 0; i < (int)items.size(); ++i) if (path == items[i].path) return i;
  return -1;
}

// A text to be stored says how many bytes it is. One that arrives shorter (a line cut on the cable,
// a request cut on the air) is refused: half a profile must never replace a whole one.
bool whole(const Arg& arg, const String& text, JsonDocument& d) {
  String len = arg("len");
  if (len.length() && (size_t)len.toInt() == text.length()) return true;
  d["ok"] = false; d["error"] = len.length() ? "the text arrived incomplete: nothing was changed" : "the text came without its length: nothing was changed";
  return false;
}

void run(const Arg& arg, JsonDocument& d) {
  String op = arg("op");
  d["ok"] = true;
  if (op == "info") { info(d); return; }
  if (op == "select") { if (shell) shell->goTo(constrain(arg("i").toInt(), 0, shell->count() - 1)); Personality::noteActivity(); info(d); return; }
  if (op == "press") {
    int idx = arg("idx").toInt();
    if (shell && (idx == 1 || idx == 2)) shell->press(arg("side") == "r" ? Side::Right : Side::Left, idx);
    Personality::noteActivity(); info(d); return;
  }
  // The head. Up and down also set the resting pitch, as a swipe on the head does. Left and right are Skylar's own.
  if (op == "head") {
    String m = arg("move");
    if (Agent::active() || Personality::asleep() || Dance::active() || Recorder::state() == Recorder::State::Recording) { info(d); d["ok"] = false; d["error"] = "the head is not free to move just now (talking, recording, dancing or asleep)"; return; }
    if (m == "up") Gimbal::nudgePitch(+8);
    else if (m == "down") Gimbal::nudgePitch(-8);
    else if (m == "left") Gimbal::turnYawBy(+15);
    else if (m == "right") Gimbal::turnYawBy(-15);
    else if (m == "home") Gimbal::home();
    else { d["ok"] = false; d["error"] = "unknown move"; return; }
    Personality::noteActivity(); info(d); return;
  }
  if (op == "status") {
    d["net"] = String(Net::stateName()) + " " + Net::ssidPlain() + ", " + Net::ip() + ", " + Net::rssi() + " dBm";
    d["voice"] = VoiceCache::statusText(); d["memory"] = Memory::statusText(); d["eyes"] = Eyes::statusText(); d["scribe"] = Scribe::statusText();
    d["ram"] = String(Net::internalFreeNow() / 1024) + " KB internal free, " + (ESP.getFreePsram() / 1024) + " KB extended";
    d["uptime"] = millis() / 60000;
    JsonArray log = d["log"].to<JsonArray>();
    for (int i = std::max(0, Log::count() - 25); i < Log::count(); ++i) log.add(Log::line(i));
    return;
  }
  // ---- archive ----
  if (op == "archive") {
    if (arg("rescan") == "1" || (!Archive::ready() && !Archive::scanning())) Archive::refresh();
    d["scanning"] = Archive::scanning(); d["found"] = Archive::found();
    const auto& items = Archive::items();
    int from = std::max(0, (int)arg("from").toInt()), n = constrain(arg("n").toInt(), 1, 30);
    d["total"] = (int)items.size(); d["from"] = from;
    JsonArray a = d["items"].to<JsonArray>();
    for (int i = from; i < (int)items.size() && i < from + n; ++i) {
      const auto& it = items[i];
      JsonObject o = a.add<JsonObject>();
      bool rec = it.kind == Archive::Kind::Recording;
      o["kind"] = rec ? "recording" : "image"; o["label"] = it.label; o["path"] = it.path; o["bytes"] = it.bytes;
      if (rec) {
        o["secs"] = it.bytes > 44 ? (int)((it.bytes - 44) / (32000 * (it.channels == 2 ? 2 : 1))) : 0;
        o["stereo"] = it.channels == 2; o["grabs"] = it.grabs;
        String wav = String(it.path) + "/audio.wav";
        o["transcript"] = Scribe::hasTranscript(wav.c_str());
        o["transcribing"] = Scribe::busy() && wav == Scribe::current();
      }
    }
    return;
  }
  if (op == "archive.delete") {
    int i = archiveIndex(arg("path"));
    if (i < 0) { d["ok"] = false; d["error"] = "not in the archive any more"; return; }
    d["ok"] = Archive::remove(i);
    if (d["ok"]) LOGF("web: deleted %s", arg("path").c_str());
    return;
  }
  if (op == "transcript" || op == "transcribe") {
    String wav = arg("path") + "/audio.wav";
    if (!allowed(wav)) { d["ok"] = false; d["error"] = "not a recording"; return; }
    if (op == "transcribe") {
      if (Scribe::busy()) { d["ok"] = false; d["error"] = "busy with another recording"; }
      else if (!Scribe::start(wav.c_str())) { d["ok"] = false; d["error"] = Net::online() ? "this recording cannot be sent" : "Skylar is not online"; }
      return;
    }
    char p[112]; Scribe::transcriptPath(wav.c_str(), p, sizeof p);
    File f = SD.open(p, FILE_READ);
    if (!f) { d["ok"] = false; d["error"] = "no transcript yet"; return; }
    String t; t.reserve(std::min<size_t>(f.size(), 12000) + 1);
    while (f.available() && t.length() < 12000) t += (char)f.read();
    d["more"] = f.available() > 0;
    f.close();
    d["text"] = t;
    return;
  }
  // ---- memory ----
  if (op == "memory") {
    int total = Memory::browseRefresh();
    int from = std::max(0, (int)arg("from").toInt()), n = constrain(arg("n").toInt(), 1, 20);
    d["total"] = total; d["from"] = from; d["days"] = Settings::memoryDays(); d["purgeable"] = Memory::purgeable(); d["summary"] = Memory::statusText();
    static Memory::Item* it = nullptr; if (!it) it = (Memory::Item*)heap_caps_malloc(sizeof(Memory::Item), MALLOC_CAP_SPIRAM);
    JsonArray a = d["items"].to<JsonArray>();
    for (int i = from; it && i < total && i < from + n; ++i) {
      if (!Memory::browseItem(i, *it)) continue;
      JsonObject o = a.add<JsonObject>();
      o["i"] = i; o["key"] = it->key; o["note"] = it->note; o["when"] = it->when; o["title"] = it->title; o["secs"] = it->seconds; o["text"] = it->text;
    }
    return;
  }
  if (op == "memory.delete") {
    Memory::browseRefresh();
    int i = arg("i").toInt();
    static Memory::Item* it = nullptr; if (!it) it = (Memory::Item*)heap_caps_malloc(sizeof(Memory::Item), MALLOC_CAP_SPIRAM);
    if (!it || !Memory::browseItem(i, *it) || arg("key") != it->key) { d["ok"] = false; d["error"] = "the list has changed: reload it"; return; }
    d["ok"] = Memory::browseDelete(i);
    return;
  }
  if (op == "note.add") { String t = arg("text"); if (!whole(arg, t, d)) return; d["ok"] = Memory::remember(arg("kind") == "place" ? "place" : "fact", t.c_str()); return; }
  if (op == "profile") { d["text"] = Memory::profile(); return; }
  if (op == "profile.set") { String t = arg("text"); if (!whole(arg, t, d)) return; t.replace("\r", ""); d["ok"] = t.length() <= 4000 && Memory::setProfile(t.c_str()); if (!d["ok"]) d["error"] = "could not save (4000 characters at most)"; return; }
  if (op == "purge") {
    if (arg("days").length()) Settings::setMemoryDays(arg("days").toInt());
    if (arg("confirm") == "1") d["removed"] = Memory::purge();
    d["days"] = Settings::memoryDays(); d["purgeable"] = Memory::purgeable();
    return;
  }
  d["ok"] = false; d["error"] = "unknown operation";
}

String reply(const Arg& arg) {
  JsonDocument d;
  run(arg, d);
  String out; serializeJson(d, out);
  ++requests;
  return out;
}

bool authorised() {
  if (server->arg("id") == tok) return true;
  server->send(403, "text/plain", "This address is out of date. Scan the code on Skylar's Network page again.");
  return false;
}

void serveFile() {
  if (!authorised()) return;
  String p = server->arg("p");
  if (!allowed(p)) { server->send(404, "text/plain", "not available"); return; }
  File f = SD.open(p, FILE_READ);
  if (!f || f.isDirectory()) { server->send(404, "text/plain", "not found"); return; }
  size_t size = f.size(), from = 0, to = size ? size - 1 : 0;
  bool ranged = false;
  String range = server->header("Range");
  if (range.startsWith("bytes=")) {
    ranged = true;
    int dash = range.indexOf('-');
    from = strtoul(range.c_str() + 6, nullptr, 10);
    if (dash > 0 && dash + 1 < (int)range.length()) to = strtoul(range.c_str() + dash + 1, nullptr, 10);
    if (from >= size) { f.close(); server->send(416, "text/plain", "out of range"); return; }
    if (to >= size) to = size - 1;
  }
  // A recording is megabytes and nothing else runs while it is sent: it goes a slice at a time, and the
  // browser asks for the next. Not at all during a conversation, where a stall is heard.
  if (to - from + 1 > kFileSlice) { to = from + kFileSlice - 1; ranged = true; }
  if (Agent::active() && to - from + 1 > 64 * 1024) { f.close(); server->send(503, "text/plain", "busy talking: try again in a moment"); return; }
  const char* type = p.endsWith(".jpg") ? "image/jpeg" : (p.endsWith(".wav") ? "audio/wav" : "text/plain; charset=utf-8");
  server->sendHeader("Accept-Ranges", "bytes");
  server->sendHeader("Cache-Control", "private, max-age=600");
  if (ranged) { char cr[64]; snprintf(cr, sizeof cr, "bytes %u-%u/%u", (unsigned)from, (unsigned)to, (unsigned)size); server->sendHeader("Content-Range", cr); }
  server->setContentLength(to - from + 1);
  server->send(ranged ? 206 : 200, type, "");
  static uint8_t* buf = nullptr; if (!buf) buf = (uint8_t*)heap_caps_malloc(8192, MALLOC_CAP_SPIRAM);
  f.seek(from);
  size_t left = to - from + 1;
  WiFiClient c = server->client();
  while (buf && left && c.connected()) {
    size_t n = f.read(buf, std::min<size_t>(left, 8192));
    if (!n || c.write(buf, n) != n) break;
    left -= n;
  }
  f.close();
  ++requests;
}

void start() {
  server = new WebServer(80);
  server->on("/skylar", HTTP_GET, []() {
    if (!authorised()) return;
    server->sendHeader("Cache-Control", "no-store");
    server->send_P(200, "text/html; charset=utf-8", (const char*)pageStart, pageEnd - pageStart);
    ++requests;
  });
  server->on("/api", HTTP_POST, []() {
    if (!authorised()) return;
    server->sendHeader("Cache-Control", "no-store");
    server->send(200, "application/json", reply([](const char* k) { return server->arg(k); }));
  });
  server->on("/file", HTTP_GET, serveFile);
  server->onNotFound([]() { server->send(404, "text/plain", "Skylar's page is at /skylar?id=..., from the code on the Network page."); });
  const char* headers[] = {"Range"};
  server->collectHeaders(headers, 1);
  server->begin();
  started = true;
  LOGF("web: page ready at http://%s/skylar (address with its code is on the Network page)", WiFi.localIP().toString().c_str());
}

String urlDecode(const String& s) {
  String o; o.reserve(s.length());
  for (size_t i = 0; i < s.length(); ++i) {
    char c = s[i];
    if (c == '+') o += ' ';
    else if (c == '%' && i + 2 < s.length() + 0 && isxdigit((uint8_t)s[i + 1]) && isxdigit((uint8_t)s[i + 2])) { char h[3] = {s[i + 1], s[i + 2], 0}; o += (char)strtol(h, nullptr, 16); i += 2; }
    else o += c;
  }
  return o;
}
}  // namespace

void Web::begin(Shell* s) {
  shell = s;
  snprintf(tok, sizeof tok, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
}

const char* Web::token() { return tok; }
const char* Web::url() {
  if (!started || WiFi.status() != WL_CONNECTED) return "";
  snprintf(address, sizeof address, "http://%s/skylar?id=%s", WiFi.localIP().toString().c_str(), tok);
  return address;
}

void Web::update(uint32_t) {
  if (!started) { if (WiFi.status() == WL_CONNECTED) start(); return; }
  server->handleClient();
}

String Web::api(const String& query) {
  return reply([&](const char* k) {
    String key = String(k) + "=";
    int at = 0;
    while (at < (int)query.length()) {
      int amp = query.indexOf('&', at); if (amp < 0) amp = query.length();
      if (query.startsWith(key, at)) return urlDecode(query.substring(at + key.length(), amp));
      at = amp + 1;
    }
    return String();
  });
}
