// VoiceCache: Skylar's fixed phrases spoken in the online agent's voice.
//
// Each fixed phrase has a file on the card, /skylar/voice/<hash>.pcm (16 kHz
// mono, 16-bit), named from the voice and the text. Speech plays the file
// when it is there and falls back to the local engine when it is not. While
// Skylar is online and idle, missing phrases are fetched one at a time from
// ElevenLabs text-to-speech, in the voice the agent uses. Once the card is
// filled, the same voice works offline. A different voice gives different
// file names, so the cache refills by itself.
//
// The fetch runs in its own task and only ever fills a buffer in PSRAM; the
// card is checked and written from the main loop.
#pragma once
#include <Arduino.h>

namespace VoiceCache {
void begin();                                        // remembers the voice from last time (flash)
void want(const char* text);                         // a fixed phrase Skylar may say (main loop only)
bool find(const char* text, char* path, size_t n);   // its cached file, if there is one
void setAllowed(bool on);                            // fetching is allowed only while online and idle
bool fetching();                                     // a fetch has a connection open right now
void update(uint32_t nowMs);                         // main loop: card checks and writes
int known();                                         // phrases registered
int cached();                                        // of those, on the card
const char* statusText();                            // one line for the status report
}
