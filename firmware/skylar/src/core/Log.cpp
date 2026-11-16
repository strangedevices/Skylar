#include "Log.h"
#include <M5Unified.h>
#include <SD.h>
#include <stdarg.h>

namespace {
char* ring = nullptr;    // kLines * kLineLen in PSRAM
int head = 0, total = 0;
uint32_t rev = 0;
bool sdReady = false;
char dayName[32] = {0};

void stamp(char* out, size_t n) {
  auto dt = M5.Rtc.getDateTime();
  if (dt.date.year >= 2024)
    snprintf(out, n, "%02d:%02d:%02d", dt.time.hours, dt.time.minutes, dt.time.seconds);
  else
    snprintf(out, n, "+%lus", (unsigned long)(millis() / 1000));
}

void dayFile(char* out, size_t n) {
  auto dt = M5.Rtc.getDateTime();
  if (dt.date.year >= 2024)
    snprintf(out, n, "/skylar/log/%04d-%02d-%02d.txt", dt.date.year, dt.date.month, dt.date.date);
  else
    snprintf(out, n, "/skylar/log/undated.txt");
}
}  // namespace

void Log::begin() {
  ring = (char*)heap_caps_calloc(kLines * kLineLen, 1, MALLOC_CAP_SPIRAM);
}

void Log::setSdReady(bool ready) { sdReady = ready; }

void Log::printf(const char* fmt, ...) {
  char body[kLineLen];
  va_list ap; va_start(ap, fmt); vsnprintf(body, sizeof body, fmt, ap); va_end(ap);
  char ts[16]; stamp(ts, sizeof ts);
  char full[kLineLen + 24];
  snprintf(full, sizeof full, "%s %s", ts, body);
  Serial.println(full);
  if (ring) {
    strncpy(ring + head * kLineLen, full, kLineLen - 1);
    ring[head * kLineLen + kLineLen - 1] = 0;
    head = (head + 1) % kLines;
    if (total < kLines) ++total;
    ++rev;
  }
  if (sdReady) {
    dayFile(dayName, sizeof dayName);
    File f = SD.open(dayName, FILE_APPEND);
    if (f) { f.println(full); f.close(); }
  }
}

int Log::count() { return total; }
const char* Log::line(int i) {
  if (!ring || i < 0 || i >= total) return "";
  int idx = (head - total + i + kLines) % kLines;
  return ring + idx * kLineLen;
}
uint32_t Log::revision() { return rev; }
