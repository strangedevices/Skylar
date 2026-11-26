#include "Net.h"
#include <WiFi.h>
#include <Preferences.h>
#include <time.h>
#include <esp_sntp.h>
#include "Config.h"
#include "Clock.h"
#include "Log.h"

namespace {
using Net::State;
String normalised(const String& in);
volatile State st = State::Off;
volatile bool wantOn = true, synced = false, clockPending = false;
bool listedOnce = false;
m5::rtc_datetime_t pendingClock;
char curSsid[33] = {0};
uint32_t changedAt = 0, freeBefore = 0;
TaskHandle_t task = nullptr;
Preferences prefs;

void set(State s) { if (s != st) { st = s; changedAt = millis(); LOGF("net: %s%s%s", Net::stateName(), curSsid[0] ? " " : "", Net::ssidPlain()); } }

uint32_t internalFree() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }

// Is the internet really there? A hotspot can hand out an address with no data behind it.
bool internetAnswers() {
  IPAddress ip;
  return WiFi.hostByName("pool.ntp.org", ip) == 1 && ip != IPAddress((uint32_t)0);
}

void syncClock() {
  // Sydney by default; "timezone" in /skylar.json takes a POSIX TZ string.
  configTzTime(config.timezone.c_str(), "pool.ntp.org", "time.google.com");
  for (int i = 0; i < 40 && sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED; ++i) vTaskDelay(pdMS_TO_TICKS(250));
  time_t now = time(nullptr);
  if (now < 1700000000) { LOGF("net: time sync timed out"); return; }
  struct tm t; localtime_r(&now, &t);
  m5::rtc_datetime_t dt;
  dt.date.year = t.tm_year + 1900; dt.date.month = t.tm_mon + 1; dt.date.date = t.tm_mday; dt.date.weekDay = t.tm_wday;
  dt.time.hours = t.tm_hour; dt.time.minutes = t.tm_min; dt.time.seconds = t.tm_sec;
  pendingClock = dt; clockPending = true;     // the RTC is on the I2C bus the main loop uses: applied in Net::update()
  synced = true;
}

// Phone hotspot names often carry a typographic apostrophe (U+2019) that is
// easy to type as a plain one in a config file, and stray spaces creep in.
// Compare names with those differences ironed out.
String normalised(const String& in) {
  String s = in; s.trim();
  s.replace("\xE2\x80\x99", "'"); s.replace("\xE2\x80\x98", "'");
  return s;
}
bool hasNonAscii(const String& s) { for (size_t i = 0; i < s.length(); ++i) if ((uint8_t)s[i] > 126) return true; return false; }

// Scan, then join the first network in the config's order that is in range.
bool joinConfigured() {
  set(State::Scanning);
  int n = WiFi.scanNetworks(false, false, false, 200);
  if (n < 0) n = 0;
  int pick = -1; String seenName;
  for (size_t c = 0; c < config.wifi.size() && pick < 0; ++c)
    for (int i = 0; i < n; ++i) if (normalised(WiFi.SSID(i)) == normalised(config.wifi[c].ssid)) { pick = (int)c; seenName = WiFi.SSID(i); break; }
  LOGF("net: scan found %d networks, %s", n, pick >= 0 ? "one is configured" : "none configured");
  if (pick < 0 && !listedOnce) {
    // Say exactly what was seen and what was wanted, once, so a mismatch can be spotted.
    listedOnce = true;
    for (int i = 0; i < n && i < 12; ++i) LOGF("net:   in range: \"%s\" (%d chars, channel %d, %d dBm)%s", WiFi.SSID(i).c_str(), (int)WiFi.SSID(i).length(), (int)WiFi.channel(i), (int)WiFi.RSSI(i), hasNonAscii(WiFi.SSID(i)) ? " [has non-ASCII characters]" : "");
    for (size_t c = 0; c < config.wifi.size(); ++c) LOGF("net:   wanted:   \"%s\" (%d chars)%s", config.wifi[c].ssid.c_str(), (int)config.wifi[c].ssid.length(), hasNonAscii(config.wifi[c].ssid) ? " [has non-ASCII characters]" : "");
    LOGF("net:   only 2.4 GHz networks can be seen (channels 1-13)");
  }
  WiFi.scanDelete();
  if (pick < 0) { curSsid[0] = 0; return false; }
  strncpy(curSsid, seenName.c_str(), sizeof curSsid - 1);     // join by the name as broadcast
  set(State::Connecting);
  WiFi.begin(seenName.c_str(), config.wifi[pick].pass.c_str());
  for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED && wantOn; ++i) vTaskDelay(pdMS_TO_TICKS(250));
  return WiFi.status() == WL_CONNECTED;
}

void netTask(void*) {
  uint32_t retryMs = 15000;
  for (;;) {
    if (!wantOn) {
      if (st != State::Off) { WiFi.disconnect(true, false); WiFi.mode(WIFI_OFF); curSsid[0] = 0; set(State::Off); }
      vTaskDelay(pdMS_TO_TICKS(500)); continue;
    }
    if (config.wifi.empty()) { set(State::NoConfig); vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
    if (WiFi.status() != WL_CONNECTED) {
      if (st == State::Connected || st == State::Online) LOGF("net: connection lost");
      { uint32_t b = internalFree(); WiFi.mode(WIFI_STA); LOGF("ram: wifi driver   %u KB free (%d KB)", (unsigned)(internalFree() / 1024), (int)((int32_t)internalFree() - (int32_t)b) / 1024); }
      WiFi.setAutoReconnect(false); WiFi.setSleep(true);
      if (!joinConfigured()) {
        set(State::Failed);
        for (uint32_t waited = 0; waited < retryMs && wantOn; waited += 500) vTaskDelay(pdMS_TO_TICKS(500));
        if (retryMs < 120000) retryMs *= 2;        // back off: 15 s, 30 s, 60 s, 2 min
        continue;
      }
      retryMs = 15000;
      set(State::Connected);
      LOGF("net: joined, ip %s, rssi %d dBm, internal RAM free %u KB (was %u KB before the radio, min ever %u KB)",
           WiFi.localIP().toString().c_str(), (int)WiFi.RSSI(), (unsigned)(internalFree() / 1024), (unsigned)(freeBefore / 1024), (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
    // Connected: confirm the internet is behind it, then keep an eye on it.
    bool ok = internetAnswers();
    if (ok && st != State::Online) { set(State::Online); if (!synced) syncClock(); }
    else if (!ok && st == State::Online) set(State::Connected);
    for (int i = 0; i < 60 && wantOn && WiFi.status() == WL_CONNECTED; ++i) vTaskDelay(pdMS_TO_TICKS(500));   // re-check every 30 s
  }
}
}  // namespace

void Net::begin() {
  prefs.begin("skylar", false);
  wantOn = prefs.getBool("wifiOn", true);
  freeBefore = internalFree();
  xTaskCreatePinnedToCore(netTask, "net", 6144, nullptr, 2, &task, 0);
  LOGF("net: %s, %d network(s) configured, internal RAM free %u KB", wantOn ? "starting" : "switched off", (int)config.wifi.size(), (unsigned)(freeBefore / 1024));
}

void Net::update(uint32_t) {
  if (!clockPending) return;
  clockPending = false;
  Clock::set(pendingClock);
  LOGF("net: clock set from the network, %04d-%02d-%02d %02d:%02d", pendingClock.date.year, pendingClock.date.month, pendingClock.date.date, pendingClock.time.hours, pendingClock.time.minutes);
}

void Net::setEnabled(bool on) { if (on == wantOn) return; wantOn = on; prefs.putBool("wifiOn", on); LOGF("net: radio %s by user", on ? "on" : "off"); }
bool Net::enabled() { return wantOn; }
State Net::state() { return st; }
const char* Net::stateName() {
  switch (st) {
    case State::Off: return "off"; case State::NoConfig: return "no networks in skylar.json"; case State::Scanning: return "scanning";
    case State::Connecting: return "connecting to"; case State::Connected: return "connected, no internet yet:"; case State::Online: return "online via"; default: return "no configured network in range";
  }
}
bool Net::online() { return st == State::Online; }
const char* Net::ssid() { return curSsid; }
// The name with typographic apostrophes made plain, for the built-in font and the log.
const char* Net::ssidPlain() { static char out[33]; String s = normalised(String(curSsid)); strncpy(out, s.c_str(), sizeof out - 1); out[sizeof out - 1] = 0; return out; }
String Net::ip() { return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("-"); }
int Net::rssi() { return WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }
bool Net::timeSynced() { return synced; }
uint32_t Net::lastChangeMs() { return changedAt; }
uint32_t Net::internalFreeBefore() { return freeBefore; }
uint32_t Net::internalFreeNow() { return internalFree(); }
uint32_t Net::internalMinEver() { return heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL); }
