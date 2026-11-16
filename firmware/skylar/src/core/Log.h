// Activity log: serial, in-memory ring (for the Log screen) and a daily file on SD.
#pragma once
#include <Arduino.h>
#include <functional>

#define LOGF(...) Log::printf(__VA_ARGS__)

namespace Log {
constexpr int kLines = 200;
constexpr int kLineLen = 96;
void begin();
void printf(const char* fmt, ...);
int count();                       // lines currently held
const char* line(int i);           // 0 = oldest held line
uint32_t revision();               // increments on every new line
void setSdReady(bool ready);
void printStats();
void update(uint32_t nowMs);       // flushes the SD log about once a second                 // serial and SD write timings since last call
}
