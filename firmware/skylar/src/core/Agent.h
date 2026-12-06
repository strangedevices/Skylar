// Agent: the online voice agent (ElevenLabs Conversational AI) over a secure
// WebSocket. Turn-taking, not barge-in: Skylar's own voice is about 44 dB
// louder in its microphones than a person at desk distance (hardware.md), so
// the microphone is closed while the agent speaks and a tap interrupts.
//
// The network runs in its own task. The microphone, the speaker and every
// switch between them stay on the main loop, like the rest of Skylar's audio.
#pragma once
#include <Arduino.h>

namespace Agent {
enum class State { Idle, Connecting, Listening, Speaking };
bool configured();                 // an agent id is in /skylar.json
bool start(bool window = false);   // false if offline, unconfigured or the audio path is busy.
                                   // window: opened by attention, so it closes itself after 15 s without anyone speaking
bool waiting();                    // connecting, or the agent has heard the user and its reply has not started
bool connectedOnce();              // the last conversation got as far as the agent answering
uint32_t endedMs();                // millis when the last conversation ended, 0 if there has been none
void stop(const char* why);        // ends the conversation and gives the audio path back
void interrupt();                  // cut the agent's current speech short and listen
bool active();                     // anything but Idle
State state();
const char* stateName();
void update(uint32_t nowMs);       // call every loop
float level();                     // 0..1 agent speech level, for the face mouth
float micLevel();                  // 0..1 microphone level while listening
const char* lastError();           // why the last conversation ended, "" if it ended normally
// Local actions the agent asks for (the "skylar_action" client tool). The main
// loop takes each request, does it, and reports back in a few words.
// Memory requests come the same way through a second tool, "skylar_memory",
// which also carries some text and a day.
struct Call { char id[72]; char tool[24]; char action[32]; char text[400]; int days; };   // days: -1 when not given
bool pollCall(Call& c);
void actionResult(const char* id, const char* text, bool isError = false);
// Something the agent should know but need not answer: where its head points,
// that it was picked up. Sent as background context; it does not interrupt.
void context(const char* text);
// Close talk, for noisy rooms. The gate is a finger on the face or someone close in
// front (people lean in when it is loud). Once the gate has been open for a second
// while Skylar listens, the rest of that conversation only hears the room while the
// gate is open: with it closed the agent is sent silence, so talk in the background
// is not taken for the person's turn, and moving away ends the turn. A conversation
// in which nobody comes close is unchanged.
void setGate(bool open);           // main loop, every pass
bool closeTalk();                  // this conversation has switched to close talk
bool gateOpen();
// Bench: the next conversation hears this 16 kHz mono WAV from the card instead of the room,
// a second and a half after each time it starts listening (three times at most). "" turns it off.
void setReplay(const char* wavPath, int times = 3);
void setTrace(bool on);            // log every message received
}
