// Memory: what Skylar keeps between conversations, on the SD card under
// /skylar/memory. The card is the source of truth; the online agent is handed
// the relevant parts when a conversation starts and asks for more with the
// skylar_memory tool.
//
//   profile.txt            stable facts about the person, written from the PC
//                          (scripts/memory.ps1) so names are typed, never transcribed
//   facts.txt              things Skylar was told to remember, and places ("we are at ...")
//   sessions/<stamp>.log   one conversation: what each side said
//   sessions/<stamp>.sum   its title and summary, fetched from ElevenLabs afterwards
//
// Only the sessions age out (purge); the profile and the facts stay until deleted.
#pragma once
#include <Arduino.h>

namespace Memory {
void begin();                                   // after the card is mounted
void update(uint32_t nowMs);                    // main loop: card writes for fetched summaries
void setAllowed(bool on);                       // summary fetches only while online and idle

// One conversation. Begin and end are called on the main loop; id() and line()
// come from the agent's network task and only touch memory, never the card.
void sessionBegin();
void sessionId(const char* id);
void line(const char* who, const char* text);
void sessionEnd(uint32_t seconds);              // writes the transcript; a conversation in which nobody spoke is dropped

bool remember(const char* kind, const char* text);        // kind: "fact" or "place"
size_t context(char* out, size_t n);                      // what the agent is told when a conversation starts
// The skylar_memory tool. Returns false if the request made no sense; out always holds the answer.
bool tool(const char* action, const char* text, int daysAgo, char* out, size_t n);

// For the Memory page: conversations and notes as one list, newest first.
struct Item { bool note; char when[48]; char title[96]; char text[1100]; int seconds; };
int browseRefresh();                            // rebuild the list from the card; returns its length
bool browseItem(int i, Item& out);
bool browseDelete(int i);                       // removes it from the card; refresh afterwards
int purgeable();                                // conversations older than the purge age (Settings::memoryDays)
int purge();                                    // deletes them; notes and the profile are never purged

void console(const String& arg);                // serial "M:<command>", see docs/hardware.md
const char* statusText();
}
