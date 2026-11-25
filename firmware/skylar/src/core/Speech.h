// Speech: local text-to-speech with SVOX Pico, half-duplex with the Recorder.
#pragma once
#include <Arduino.h>

namespace Speech {
void begin();                       // starts the Pico engine on core 0 (~1.1 MB PSRAM)
bool say(const char* text, bool fixed = true);   // queues an utterance; false if the mic owns the audio path.
                                    // fixed: a stock phrase, played in the agent's voice when it is cached on the card
void stop();                        // drops queued text and playback
void setVolume(int v);              // 0..255, default 240
void setMuted(bool m);              // muted: say() is refused and anything playing stops
bool isMuted();
int volumeNow();
void update(uint32_t nowMs);        // feeds the speaker; call every loop
bool isSpeaking();                  // audio is queued or playing
float level();                      // 0..1 recent output level (drives the face mouth)
uint32_t lastFirstAudioMs();        // latency of the last utterance, for the log
}
