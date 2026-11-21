// Archive index: what is on the card, newest first. Rebuilt by scanning on demand.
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
void rescan();                       // walks /skylar/images and /skylar/recordings
const std::vector<Item>& items();
bool remove(int index);              // deletes the file or the whole session folder
uint32_t lastScanMs();
}
