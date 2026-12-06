# Skylar specification

Skylar is an audio and imaging personal companion, an "Oni", built on the
M5Stack StackChan with custom firmware. It is **fall-forward**: always useful
and interactive on its own, and it reaches for more capable AI whenever a
Wi-Fi backend or a USB tether is available.

This document describes what is built and what comes next: local mode
(complete 24 Nov 2026), and online the voice agent, the memory and the eyes
(25 Nov to 5 Dec 2026). Measurements and the reasons behind the engineering
choices are in [hardware.md](hardware.md).

## 1. Tiers

| Tier | Available when | Brings | Status |
|---|---|---|---|
| Local | always (red border) | state-machine personality, voice commands, local speech, recorder, interview, camera, archive, gimbal behaviours, proximity | built |
| Tethered | USB host program or LAN backend reachable | LLM conversation, STT, better TTS, image captioning through the host's keys | planned |
| Online | Wi-Fi with internet and keys in config (green border) | ElevenLabs voice agent, memory across conversations, photos described in words, stock phrases in the agent's voice, transcripts of recordings, a control page for a phone (built); a second voice provider, captions for the archive (planned) | built, growing |

The tier is detected continuously and shown by the border colour: green
online, red local (amber is reserved for tethered). Moving between tiers must never interrupt a
local function.

## 2. Screens

320x240 landscape. A 1 px status border, two 39 px side columns of three
buttons, and a 240x238 centre panel. In each column the **middle** button
changes screen (left = previous, right = next); the top and bottom buttons
belong to the current screen.

| # | Screen | What it does |
|---|---|---|
| 1 | Face (default) | The Oni face: eyes that look and widen, blink, mouth that follows speech, purple hair. Tap the middle for attention; touch elsewhere to turn the head. Buttons: talk (starts or ends a conversation with the online agent) and sleep on the left, lock and snap on the right |
| 2 | Recorder | 16 kHz mono WAV to the card, optional image grab every 5/15/60 s, snap, play |
| 3 | Interview | Guided two-person stereo recording (section 6) |
| 4 | Dance | Start and stop a dance by touch; speed slow/normal/fast; voice on/off |
| 5 | Camera | Live view at 10 fps, shutter (button or tap), live/pause |
| 6 | Archive | Browse images and recording sessions newest first; play; delete with a second press |
| 7 | Memory | What Skylar remembers, one item at a time, newest first: each conversation's title and summary, and the notes and places it was asked to keep. Drag sideways to browse, up and down to read. Delete with a second press. Purge page: remove conversations older than a set age (60 days, in 15-day steps), second press to confirm; notes, places and the profile are never purged |
| 8 | Network | Wi-Fi state, network joined, signal, address, clock source, tier; Wi-Fi on/off. Networks and keys come from `/skylar.json` |
| 9 | Settings | Volume slider, microphone gain slider, clock setter, battery state |
| 10 | Help | Scrollable summary of touch, voice and behaviours |
| 11 | Log | Scrolling activity log, also written daily to the card |

Left from the Face goes to the Log.

## 3. Attention

Skylar is not a wake-word device. It comes to attention on:

- a tap in the middle of the face;
- a hand within about 12 cm of the front for a quarter of a second (Face
  screen only, and not while the screen is being touched).

Attention opens a ten-second listening window. A grey "hang on a sec ..." bar
appears, then turns cyan with "speak now" after about a second, once the
audio front end has a noise baseline. A recognised command lands about three
seconds after it is spoken.

**Online, attention opens a conversation with the voice agent instead** (section
10). The bar reads "hang on a sec ..." while it connects and while the agent
is working on a reply, and "speak now" when it is the person's turn. The
conversation closes itself after 15 seconds of listening with nobody
speaking. If the agent cannot be reached, the local window opens as above.

Attention also: wakes Skylar if asleep (and only wakes it), ends a dance
after its first five seconds, and stops a recording after its first two
seconds (on any screen, since the microphone is busy and cannot hear "stop").

## 4. Voice commands

MultiNet7 English with a custom list of 54 phrases. Rules learned in use:
phrases need three syllables or more, and no two may differ by a
similar-sounding word. Speak from normal desk distance; within 10 cm the
microphones overload.

| Purpose | Phrases |
|---|---|
| Greeting | hello skylar, hi skylar, hey skylar, hello there |
| Record | start recording, record this |
| Play | play the recording, play it back |
| Interview | start an interview, open the interview |
| Photo | take a photo, take a picture; show the last photo, show the last picture |
| Head | look at me; look around, have a look around; tilt your head up/down, look up/down a little; turn your head left/right, look to the left/right |
| Dance | dance for me, lets dance, start dancing, do a dance; open the dance page |
| Voice | speak louder, speak up, volume up; speak quieter, volume down; stop talking; be quiet, mute your voice; you can speak now, talk to me again |
| Screens | show your face, show the log; open the camera / recorder / archive / settings |
| Help | show me help, what can you do, explain yourself, help me please |
| Time and sleep | what time is it; go to sleep, good night skylar |

Head left and right are Skylar's own. Head up and down by voice move 8
degrees and become the resting pitch.

## 5. Personality

Home is head front and centre, as a person's would be. States:

```
Attentive --(8 s with no activity)--> Idle        head returns to centre
Idle --(15-45 s quiet, allowed)--> LookingAround  slow glances, then centre
LookingAround --(activity)--> Attentive           head to centre
any --(listening, recording, playing, camera, interview)--> Busy --> Attentive
Idle --(5 min quiet, on battery)--> Drowsy --(10 min more)--> Asleep
any --(dance command or page)--> Dancing --(attention or 60 s)--> Attentive
```

- **Looking around** is allowed only on the Face screen, with the battery
  above 50 % or on USB power, and with nothing in proximity range. Glances
  are 20-70 degrees to either side around the resting pitch, eyes leading
  the head. At most once every four minutes a glance keeps a photo.
- **Noticing.** Something within about 20 cm, short of the attention
  threshold, freezes a look-around with a questioning face until three
  seconds after it leaves. Eyes widen, pupils dilate and the body LEDs fill
  continuously as something approaches. Spoken remarks about it happen only
  on the Face screen.
- **Moved and turned.** Picked up or pushed: alert face and a remark; wakes
  if asleep. Rotated on its base by 20 degrees or more: curious face, a
  remark, and the proximity memory is cleared.
- **Sleep.** "Go to sleep", the Face screen's sleep button, or ten minutes
  drowsy on battery. A good-night line, head bowed, eyes closed with
  drifting z's, screen nearly off, LEDs dark, servo power cut. A tap, a
  touch on the screen or a close approach wakes it.
- **Dance.** Six move patterns on a beat, expressions, LED colour flashes
  and shouts, until attention (after five seconds) or sixty seconds.
- **Voice.** Skylar is curious, a little cheeky and fond of company. Lines
  are reactions, not status reports ("Interesting.", "Well well.", "Suit
  yourself.", "Nighty night."), so that the local personality and the online
  voice agent feel like the same creature. Remarks are never closer
  than six seconds apart and never repeat back to back. **Lock** (the Face button, or "be quiet") silences
  all speech and switches the proximity sensor's reactions off, for carrying Skylar about:
  no approach attention, no noticing, no wake from sleep by a hand. Everything else carries on.
  It is kept across a restart.

## 6. Interview

For two people facing each other across Skylar.

1. A photo of the interviewer.
2. "Interview in twelve seconds. Turn me to face your guest." From here all
   senses are suspended (taps, proximity, being moved); only the on-screen
   stop button cancels.
3. Twelve seconds from the end of the announcement, with "Ten" and "Five"
   spoken and the count on screen.
4. "Interview commencing", a photo of the guest, then in one move the head
   turns 90 degrees and tips straight up, so one microphone faces each
   person.
5. A stereo recording into a session folder ending `-interview`, until
   stopped by the button, a firm hold on the head or a hand close in.
6. The head returns to centre.

## 7. Gimbal

- Pitch is clamped to 5-85 degrees. The **resting pitch** is whatever a
  person last set, because Skylar may sit on a desk, a tripod or a robot
  base: a swipe or hold on the head, a touch on the top or bottom of the
  face, a voice command, or moving the head by hand while Skylar is at
  rest. Behaviours never change it. It is saved across restarts.
- Yaw by touch stops at detents at centre and 90 degrees either side.
- Top of head: swipe front to back = look up; back to front, or press and
  hold, = look down.
- Servo power is cut while recording, listening and asleep: powered servos
  put a chirp into the microphones.

## 8. SD card layout

```
/skylar.json                       wifi list, provider keys (see skylar.example.json)
/skylar/
  recordings/YYYY-MM-DD/HHMMSS[-interview]/   audio.wav, grab_NNN.jpg, transcript.txt
  images/                          img_*.jpg (snaps), look_*.jpg (look-around)
  log/YYYY-MM-DD.txt               activity log
  listen/win-NNN.wav               listening windows, only when capture is switched on
  voice/<hash>.pcm                 fixed phrases in the agent's voice (fetched when online)
  memory/profile.txt               who Skylar lives with (sent from the PC)
  memory/facts.txt                 notes and places it was asked to keep
  memory/sessions/<time>.log/.sum  each conversation: what was said, and its title and summary
  memory/seen/<time>.txt           what a photo showed, in words
```

Volume, microphone gain, dance settings, the resting pitch, the lock, the
purge age and the eyes agent's id live in the ESP32's flash, not on the card. The card is FAT32 and readable on a PC.

## 9. Firmware architecture

PlatformIO, Arduino core 3.3 (espressif32 8.x), `M5StackChan` BSP on
`M5Unified` / `M5GFX`, ArduinoJson, pololu VL53L0X, ESP-SR MultiNet from the core, SVOX Pico
via `lib/picotts` (the esp-picotts submodule). One 10 MB app slot and a model
partition (`partitions_skylar.csv`); no OTA.

| Module (`src/core`) | Role |
|---|---|
| Personality | the state machine, remarks, sleep, look-around |
| Listen, `sr/sky_sr` | listening windows and MultiNet (a patched copy of the Arduino ESP_SR layer) |
| Speech | Pico text-to-speech with a pre-roll buffer; plays a cached phrase when there is one |
| VoiceCache | fixed phrases in the agent's voice, fetched when online and idle, kept on the card |
| Recorder, Interview, Camera, Archive, Sound | capture, the interview sequence, stills, the card index, the shutter click |
| Gimbal, MoveSense, Proximity, Range, TopSensor, Leds | motion, IMU, proximity (infrared, or the ToF range sensor when fitted), the head touch sensor, body LEDs |
| Dance | the dance |
| Net | Wi-Fi from the config, NTP, the online tier; runs in its own task |
| Agent | the online voice agent: secure WebSocket, turn-taking audio, the three client tools |
| Memory | profile, notes, conversation transcripts and summaries, things seen; what the agent is told on connect |
| Eyes | a photo into words, through the second (text-only) agent |
| Scribe | a recording into words (ElevenLabs speech-to-text), saved beside the audio |
| Web | the control page served to a phone or PC, and its operations |
| Mem | keeps internal RAM free: secure-connection buffers go to PSRAM |
| Settings, Config, Clock, Log | flash preferences, `/skylar.json`, validated RTC, activity log |

`src/ui` holds the shell (border, columns, screen chain, touch routing) and
`src/screens` one class per screen. The audio path is half duplex: the
microphone and speaker cannot run together on this board.

## 10. Online: what is built, and what is next

1. **Network page**: done 25 Nov. Wi-Fi joins the first network from
   `/skylar.json` that is in range, the border turns green when the
   internet answers, and the clock is set from the network (timezone from
   the config, Sydney by default).
2. **Online voice agent**: ElevenLabs Conversational AI and the OpenAI
   Realtime API, chosen in settings. Benched 25 Nov: full duplex is possible
   with one shared I2S port, but Skylar's own voice is about 44 dB louder in
   its mics than a person at desk distance, so the agent is **turn-taking**:
   the microphone is not sent while the agent speaks, and a tap or a close
   approach interrupts. See hardware.md. **ElevenLabs is built** (25 Nov):
   the Face screen's talk button starts a conversation and ends it; a tap
   on the face cuts the agent's reply short. The agent, its voice
   and its prompt are set up on the ElevenLabs side; the card holds only
   the agent id and key. Every local
   voice command is also an action the agent can ask for, through the
   client tool `skylar_action`; actions that need the audio path or the
   servos for a while (record, play back, interview, dance, look around,
   sleep) run as soon as the agent has said goodbye. The agent's prompt,
   settings and tools live in `agent/` and are deployed with
   `scripts/agent.ps1`, which takes the action list from the firmware.
   Online, a hand close to the face opens a conversation that closes itself
   when nobody speaks; offline the same gesture opens the local listening
   window. Still to do: a voice command to start it, the head and face
   reacting during a conversation, a shorter wait before replies, OpenAI.
   **Close talk** (6 Dec): in a noisy room, lean in to about 25 cm or hold a
   finger on the face; from then on that conversation only listens while
   you are close or touching, and moving away ends your turn.
3. **Memory**: stage 1 built 26 Nov to 5 Dec. A profile typed on the PC,
   notes and places the agent is asked to keep (`skylar_memory`), a
   transcript and summary of every conversation, the Memory page for review,
   delete and purge. Only conversations and things seen age out. Still to do:
   things seen on the Memory page, and "insights" worked out upstream from
   the summaries.
4. **Eyes**: built 5 Dec. A second, text-only agent on an image-capable
   model describes a photo in about six seconds (`skylar_eyes`); look-around
   photos are described in the background when online and idle. The voice
   agent hears the description, it never sees the picture.
5. **Transcription**: built 6 Dec. Each new recording and interview is sent
   to ElevenLabs Scribe when Skylar is next online and saved beside the audio
   as `transcript.txt`, split by speaker. The Archive page shows it (tap a
   recording that has none to make one) and the agent reads the last one
   through `skylar_memory`. Still to do: a summary kept in memory, and the
   backlog of older recordings.
6. **Tethered mode**: a USB serial link to a host program supplying LLM, STT
   and TTS.
7. **Archive search** by date, tag and caption.
8. **Local vision glances** (stretch): face triggering and tracking, and simple
   events such as a raised hand, during look-arounds, gated by ambient light
   and proximity. Feasible in short glances; see
   [vision-feasibility.md](vision-feasibility.md).

## 11. Open items

- Pop filters over the two microphone ports (they overload within 10 cm);
  keep the proximity window and camera clear.
- The time-of-flight sensor on PORT.A is fitted and drives approach and
  noticing (4 Dec). Still to do: test it in daylight, and use its range
  beyond 20 cm to notice someone walking up.
- The web control page (6 Dec) covers the archive, the memory, the profile
  and a remote for every screen, over Wi-Fi (QR code on the Network page) or
  the USB cable (`scripts/web.ps1`). Still to do there: Wi-Fi networks and
  keys, settings, things seen, and playing recordings over the cable.
- Richer low-battery behaviour.
- NFC, IR and BLE are present in the hardware and unused.

The top sensor's plain tap is not used (26 Nov): it fired by itself too often. Swipes and a firm hold remain.
