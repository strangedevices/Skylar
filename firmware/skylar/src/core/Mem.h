// Mem: keeps internal RAM for the things that must have it. The ESP32-S3 has
// about 200 KB of internal RAM free after start-up and 8 MB of PSRAM; left to
// the prebuilt core's defaults, a single secure connection takes 48 KB of the
// internal RAM. See docs/hardware.md, "Internal RAM".
#pragma once
#include <Arduino.h>

namespace Mem {
void begin();                 // call first in setup(), before anything opens a secure connection
uint32_t internalFree();
uint32_t internalLargest();
uint32_t tlsInPsram();        // bytes the TLS library currently holds in PSRAM (0 = redirect not working)
}