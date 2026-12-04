// Eyes: a description of a photo, from a second ElevenLabs agent ("Skylar
// eyes", agent/eyes in the repo) that runs on an image-capable model and only
// ever exchanges text. One photo per short conversation: connect, upload the
// JPEG, ask, keep the answer, hang up. The voice agent never sees a picture;
// it is handed the words.
//
// Photos leave the device for this. Nothing is sent unless an eyes agent id
// has been set (serial E:id:<id>, or scripts/eyes.ps1 send), and background
// description of look-around photos can be switched off (E:bg:0).
#pragma once
#include <Arduino.h>

namespace Eyes {
void begin();
void update(uint32_t nowMs);
bool configured();                         // an eyes agent id and an API key are present
bool busy();
void setAgentId(const char* id);           // kept in flash; "" forgets it
bool background();                         // describe look-around photos when online and idle
void setBackground(bool on);
// Ask for a description of a JPEG on the card (main loop only). question may be "".
// tag comes back with the answer. False if busy, offline or not configured.
bool describe(const char* jpgPath, const char* question, int tag);
// True once when a request has finished. ok false: text says what went wrong.
bool poll(int& tag, bool& ok, char* text, size_t n, char* path, size_t pathLen);
const char* statusText();
}
