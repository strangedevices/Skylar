#include "Log.h"
#include "Clock.h"
#include <M5Unified.h>
#include <SD.h>
#include <stdarg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

using Log::kLineLen; using Log::kLines;
static void emit(const char* body);

namespace {
char* ring = nullptr;    // kLines * kLineLen in PSRAM
int head = 0, total = 0;
uint32_t rev = 0;
bool sdReady = false;
TaskHandle_t mainTask = nullptr;
QueueHandle_t pending = nullptr;
uint32_t serialMaxUs = 0, serialTotUs = 0, sdMaxUs = 0, sdTotUs = 0, lines = 0;
char dayName[32] = {0};
File logFile;
uint32_t lastFlush = 0;
bool dirty = false;

void stamp(char* out, size_t n) {
  auto dt = Clock::now();
  if (dt.date.year >= 2024)
    snprintf(out, n, "%02d:%02d:%02d", dt.time.hours, dt.time.minutes, dt.time.seconds);
  else
    snprintf(out, n, "+%lus", (unsigned long)(millis() / 1000));
}

void dayFile(char* out, size_t n) {
  auto dt = Clock::now();
  if (dt.date.year >= 2024)
    snprintf(out, n, "/skylar/log/%04d-%02d-%02d.txt", dt.date.year, dt.date.month, dt.date.date);
  else
    snprintf(out, n, "/skylar/log/undated.txt");
}
}  // namespace

void Log::begin() {
  mainTask = xTaskGetCurrentTaskHandle();
  pending = xQueueCreate(12, kLineLen);
  ring = (char*)heap_caps_calloc(kLines * kLineLen, 1, MALLOC_CAP_SPIRAM);
}

void Log::setSdReady(bool ready) { sdReady = ready; if (!ready && logFile) { logFile.close(); } }

void Log::update(uint32_t nowMs) {
  char queued[kLineLen];
  while (pending && xQueueReceive(pending, queued, 0) == pdTRUE) emit(queued);
  if (dirty && logFile && nowMs - lastFlush >= 1000) { logFile.flush(); dirty = false; lastFlush = nowMs; }
}

// Lines from other tasks (network, recogniser) are queued and written by the
// main loop: the SD card shares the display's SPI bus and the ring is not locked.
void Log::printf(const char* fmt, ...) {
  char body[kLineLen];
  va_list ap; va_start(ap, fmt); vsnprintf(body, sizeof body, fmt, ap); va_end(ap);
  if (mainTask && xTaskGetCurrentTaskHandle() != mainTask) {
    if (pending) xQueueSend(pending, body, 0);
    return;
  }
  emit(body);
}

static void emit(const char* body) {
  char ts[16]; stamp(ts, sizeof ts);
  char full[kLineLen + 24];
  snprintf(full, sizeof full, "%s %s", ts, body);
  uint32_t t0 = micros();
  Serial.println(full);
  uint32_t d = micros() - t0; serialTotUs += d; if (d > serialMaxUs) serialMaxUs = d; lines++;
  if (ring) {
    strncpy(ring + head * kLineLen, full, kLineLen - 1);
    ring[head * kLineLen + kLineLen - 1] = 0;
    head = (head + 1) % kLines;
    if (total < kLines) ++total;
    ++rev;
  }
  if (sdReady) {
    uint32_t s0 = micros();
    char want[32]; dayFile(want, sizeof want);
    if (!logFile || strcmp(want, dayName) != 0) {
      if (logFile) logFile.close();
      strcpy(dayName, want);
      logFile = SD.open(dayName, FILE_APPEND);
    }
    if (logFile) { logFile.println(full); dirty = true; }
    uint32_t sd = micros() - s0; sdTotUs += sd; if (sd > sdMaxUs) sdMaxUs = sd;
  }
}

int Log::count() { return total; }
const char* Log::line(int i) {
  if (!ring || i < 0 || i >= total) return "";
  int idx = (head - total + i + kLines) % kLines;
  return ring + idx * kLineLen;
}
uint32_t Log::revision() { return rev; }
void Log::printStats() {
  Serial.printf("log stats: %lu lines, serial avg %lu us max %lu us, sd avg %lu us max %lu us\n",
    (unsigned long)lines, (unsigned long)(lines ? serialTotUs / lines : 0), (unsigned long)serialMaxUs,
    (unsigned long)(lines ? sdTotUs / lines : 0), (unsigned long)sdMaxUs);
  serialMaxUs = serialTotUs = sdMaxUs = sdTotUs = lines = 0;
}
