// Scribe: a recording into words, with ElevenLabs speech-to-text (Scribe).
// The WAV on the card is sent as mu-law (half the bytes of 16-bit PCM, the
// same transcript) and the text that comes back is saved beside the audio as
// transcript.txt, split by speaker (told apart by voice). An interview's two
// channels are mixed to one first: see Scribe.cpp for why.
//
// Recordings leave the device for this. Nothing is sent without an API key in
// /skylar.json, and transcribing each new recording by itself can be switched
// off (serial S:auto:0); older recordings are only ever sent when asked for.
#pragma once
#include <Arduino.h>

namespace Scribe {
void begin();
void update(uint32_t nowMs);                  // main loop: feeds the file to the network task, writes the transcript
bool configured();                            // an API key is present
bool busy();
bool automatic();                             // transcribe each new recording when online
void setAutomatic(bool on);
bool start(const char* wavPath);              // false if busy, offline, unconfigured or the file is unusable
void cancel(const char* why);
float progress();                             // 0..1 of the upload; 1 while waiting for the text
const char* current();                        // the WAV being transcribed, "" if none
void transcriptPath(const char* wavPath, char* out, size_t n);   // where its transcript lives
bool hasTranscript(const char* wavPath);
bool poll(bool& ok, char* wavPath, size_t n); // true once when a transcription has finished
const char* statusText();
}
