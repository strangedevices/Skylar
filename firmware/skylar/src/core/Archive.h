// Archive index: what is on the card, newest first.
//
// Reading the card takes seconds (4.4 s for 300 items), so it is not done when
// someone opens the Archive page. The index is read once after start-up, a few
// milliseconds at a time from the main loop, and kept up to date from then on:
// a new photo or recording is added as it is made, a deleted one is taken out.
// A re-read can be asked for; the old index stays in use until the new one is whole.
#pragma once
#include <Arduino.h>
#include <vector>

namespace Archive {
enum class Kind { Image, Recording };
struct Item {
  Kind kind;
  char path[96];     // image file, or the recording session folder
  char label[40];    // "2026-11-16 14:03:05" or "undated up000013"
  uint32_t bytes;    // image size, or audio.wav size
  uint8_t channels;  // recording: 1 mono, 2 stereo
  int grabs;         // recording: image grabs in the session
};
void update(uint32_t nowMs, bool allowed);   // main loop: a slice of a read in progress (allowed: nothing time-critical is using the card)
void refresh();                      // read the card again, in the background
void rescan();                       // read it now and wait for it (seconds): only where there is no other way
bool ready();                        // an index exists
bool scanning();                     // a read is in progress
int found();                         // items found so far by the read in progress
uint32_t revision();                 // changes whenever the index does
const std::vector<Item>& items();
void added(const char* imagePath, uint32_t bytes);                                    // a photo was just saved
void addedRecording(const char* sessionPath, uint32_t wavBytes, int channels, int grabs);   // a recording just finished
bool remove(int index);              // deletes the file or the whole session folder
uint32_t lastScanMs();               // how long the last read took, 0 if there has been none
}
