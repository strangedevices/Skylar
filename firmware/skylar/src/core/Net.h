// Net: Wi-Fi from /skylar.json, clock from NTP, and the tier Skylar is in.
// Everything slow (scan, connect, DNS, NTP) runs in its own low-priority task,
// so the interface never waits on the network. Losing the network never
// interrupts a local function.
#pragma once
#include <Arduino.h>

namespace Net {
enum class State { Off, NoConfig, Scanning, Connecting, Connected, Online, Failed };
void begin();                      // starts the task; connects to the first configured network that is in range
void update(uint32_t nowMs);       // main loop: applies things that must happen there (the RTC write)
void setEnabled(bool on);          // radio on or off (persisted)
bool enabled();
State state();
const char* stateName();
bool online();                     // connected and the internet answered
const char* ssid();                // network joined, or being tried (as broadcast)
const char* ssidPlain();           // the same with typographic apostrophes made plain, for display
String ip();
int rssi();                        // dBm, 0 when not connected
bool timeSynced();
uint32_t lastChangeMs();
// Memory, for deciding what else can live beside the network stack.
uint32_t internalFreeBefore();     // internal RAM free just before the radio started
uint32_t internalFreeNow();
uint32_t internalMinEver();
}
