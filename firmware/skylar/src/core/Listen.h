// Listen: ESP-SR MultiNet command recognition on the CoreS3 mics, fed from
// M5Unified's mic through a capture task and ring. No wake word: a window
// opens on attention and closes on a command, a timeout or a stop.
#pragma once
#include <Arduino.h>

namespace Listen {
enum Cmd {
  CMD_NONE = -1,
  CMD_RECORD, CMD_STOP, CMD_PHOTO, CMD_LOOK_AT_ME, CMD_LOOK_AROUND, CMD_TIME,
  CMD_SLEEP, CMD_LOUDER, CMD_QUIETER, CMD_FACE, CMD_LOG, CMD_HELLO, CMD_DANCE, CMD_MUTE, CMD_UNMUTE, CMD_PLAY, CMD_SHOW_PHOTO, CMD_OPEN_CAMERA, CMD_OPEN_RECORDER, CMD_OPEN_ARCHIVE, CMD_OPEN_SETTINGS, CMD_HELP, CMD_INTERVIEW, CMD_HEAD_UP, CMD_HEAD_DOWN, CMD_HEAD_LEFT, CMD_HEAD_RIGHT, CMD_OPEN_DANCE, CMD_COUNT
};
enum class Event { None, Command, Timeout };

void begin();                        // loads models and starts the SR tasks (paused)
bool start();                        // opens a listening window (mic on, command mode)
void stop();                         // closes it (mic off)
void closeMic();                     // stops capture; the window stays open while buffered audio drains to the model
bool isDrained();                    // true once everything captured has been fed
bool isListening();
Event poll(int& cmd);                // drain one event per call, from the main loop
const char* cmdName(int cmd);
int lastPhraseId();                  // which phrase variant matched the last command
float level();                       // mic input level 0..1 while listening
void setDebugWav(bool on);           // write each window's audio to /skylar/listen-debug.wav
void setMicGain(int g);              // M5Unified magnification while listening (default 4; 16 corrupts)
void setFillGain(int g);
void clearScratch();                 // runtime command editing (debug): build a list, then apply
void addScratch(int id, const char* phrase);
void applyCommands(bool defaults);   // true = restore the built-in list
void setNoPause(bool on);            // keep the SR feed running between windows (default on)
void setExperiment(bool clean, bool noise);   // debug toggles: MultiNet reset per window, noise padding in replay             // extra gain into the recogniser, default 2
void update(uint32_t nowMs);         // timing for the cue
bool cueDue();                       // true once per window, ~0.9 s after open: show the "speak now" cue
void setReplay(const char* path, int silenceMs);   // debug: feed a WAV from the card instead of the mic ("" = mic)
}
