# Skylar specification (draft 2, 16 Nov 2026)

Skylar is an audio and imaging personal companion, an "Oni", built on the
M5Stack StackChan with custom firmware. It is **fall-forward**: always useful
and interactive on its own, and it reaches for more capable AI whenever a
Wi-Fi backend or a USB tether is available. This document is the working spec.
Bench results are in section 1; items marked **[verify]** are still open.

## 1. Decisions (settled 16 Nov 2026)

1. **Button geometry.** 1 px border, two 39 px side columns, 240 px centre
   panel, three buttons per column 79, 79 and 80 px tall.
2. **Proximity.** The spatial map is designed for two sources: the head's
   LTR-553 (near field, 2 to 10 cm) from day one, and a Grove VL53L1X
   time-of-flight unit on PORT.A (to 4 m, facing forward) added later.
3. **Full 360 yaw.** Required. Bench result (16 Nov): the servo reports a
   valid angle only across a 256 degree arc (-128 to +128); the remaining
   ~104 degrees is a dead zone where the BSP returns junk (clamped +/-1280,
   0, or spurious values near 45 to 57). At velocity 300 the head turns about
   125 degrees per second, so a full turn takes 2.9 s and the dead zone
   lasts about 0.8 s. Skylar keeps its own heading: position moves inside the
   arc, velocity rotation through the dead zone with the BMI270 gyro
   integrating heading, and re-sync to the servo reading when it becomes
   valid again (monotonic, not clamped, not 0).
4. **Tethered mode.** A USB-C serial link to a host program on a laptop or
   phone that supplies LLM, STT and TTS over a framed protocol. A LAN backend
   over Wi-Fi is the same tier without the cable.
5. **Online voice.** ElevenLabs Conversational AI and the OpenAI Realtime
   API, both WebSocket, selected in settings.
6. **Config file.** `/skylar.json` in the SD root.
7. **Full-duplex audio.** NOT available through M5Unified on the CoreS3.
   The 16 Nov bench that "verified" it was misread: whenever the speaker is
   running, the mic data is full-scale garbage (the two share the I2S clock
   pins and M5Unified drives them from separate ports). A recording made with
   the speaker stopped is clean. Skylar therefore runs the audio path
   half-duplex: mic only while recording or listening, speaker only while
   playing or speaking, switched by the Recorder. Online voice conversation
   will need either turn-taking (agent speaks, then listens) or a custom
   single-port full-duplex I2S driver for the ES7210 and AW88298, which is a
   separate bench item. **[verify]**8. **Local TTS.** SVOX Pico via esp-picotts, verified 16 Nov on the CoreS3
   (`firmware/bench-tts`, en-GB voice). Built with -O2 it runs at about
   0.95x real time: a short greeting starts in 0.36 s, a 7.8 s sentence
   starts in 1.5 s and finishes 1.8 s after its own length. Work area is
   1.1 MB of PSRAM; the two language blobs (1 MB) are embedded in the app
   image and read from flash. Skylar will pre-roll about one second of
   audio before playback so speech is gapless, keep utterances short, and
   pre-render fixed phrases to WAV on the SD card. Loading the blobs from SD
   instead of embedding stays an option if the app image gets tight.
9. **Screen chain.** Face, Recorder, Camera, Archive, Transcribe, Settings,
   Log. Top-left on Face wraps to Log.
10. **Power.** USB and battery used equally: two power profiles switched on
    charger state. On battery: dimmer screen, Wi-Fi off when idle, no
    look-around sweeps, torque released sooner.
## 2. Tiers (fall forward)

| Tier | Available when | Brings |
|---|---|---|
| Local | always | state-machine personality, MultiNet voice commands, Pico TTS and recorded phrases, recorder, camera, archive by date and tag, gimbal behaviours, proximity map |
| Tethered | USB host program or LAN backend reachable | LLM conversation, STT, better TTS, image captioning, all through the host's keys |
| Online | Wi-Fi with internet and keys in config | ElevenLabs or OpenAI voice agent, transcription, cloud vision, captions for the archive |

The tier is detected continuously and shown by the border colour. Moving
between tiers never interrupts a local function; a recording keeps going when
Wi-Fi drops.

## 3. Attention and activation

Not a wake-word device. Skylar comes to attention on:

- a click on the top touch sensor (Si12T, three zones, BSP decodes click and
  forward/backward swipe);
- a tap near the centre of the central panel on the face screen;
- a very close proximity reading: a hand within about 4 cm of the front for
  a quarter of a second, on the Face screen only and not while the LCD is
  being touched. *Built 21 Nov; see the calibration table in hardware.md.*

On attention Skylar: brightens the face, turns toward the stimulus if it can
infer a direction (touch panel zone, screen touch position, or the most
recent near reading in the proximity map), and enters Listening for a short
window. MultiNet listens for commands during that window; the online agent is
opened only in the online tier and only if the user chose it in settings.

## 4. Screens

Common layout on the 320x240 landscape display:

- 1 px border on all four sides, colour = status: green online, amber
  tethered, red local only; a rotating white dash pattern while working.
- Left column x 1..39, right column x 280..318, centre panel x 40..279
  (240 wide) by y 1..238 (238 tall).
- Three buttons per column, 79 px tall. Top buttons cycle screens: top-left
  goes to the previous screen, top-right to the next. The other four are per
  screen.

Screen chain (top-right advances; top-left on Face wraps to Log):

1. **Face** (default). Animated Skylar Oni face: eyes that look in a
   direction, mouth that speaks (phoneme-ish amplitude driven), expressions
   (neutral, happy, curious, thinking, sleepy, alarmed). Tap centre =
   attention. Touch left/right of centre turns the head that way. Side
   buttons: mute, sleep, talk (online), snapshot.
2. **Recorder.** Record and play audio (16 kHz mono WAV to SD), optional
   image grab every N seconds into the same session folder. Buttons: record,
   stop, play, grab interval. *Built 16 Nov: gapless capture via a core-0
   task, playback normalised to 75 % full scale, grabs every 5/15/60 s,
   snap. While recording the speaker is stopped and servo power is cut (both
   corrupt or pollute the mic), so the head is parked and Skylar is silent.*
3. **Camera.** Live view from the GC0308, shutter, saves JPEG to the archive.
   The sensor is brought up per still (280 ms) because background streaming
   drops lines under display load. *Built 16 Nov: live view scaled 0.75 into
   the panel at 10 fps (no partial frames at that rate), shutter button and
   tap-to-shoot, live/pause; the sensor is released on leaving the screen.*
4. **Archive.** Browse images and recordings by date and session; search by
   date, tag and (online) caption text. Buttons: prev, next, tag, delete.
5. **Transcribe** (online only). Pick a recording, send to ElevenLabs Scribe
   or OpenAI transcription, show and save the text beside the audio.
6. **Settings.** Wi-Fi selection from config, volume, brightness, provider
   choice, servo home, proximity calibration, sleep timers.
7. **Log** (last). Scrolling activity log, scrollable by drag, also written to
   SD. Top-left from Face lands here.

Every app screen is also a tool the assistant can call (start recording,
take photo, find images from Tuesday, read battery) in tethered and online
tiers.

## 5. Offline personality: a state machine

First version built 21 Nov 2026 (`core/Personality.cpp`). Home is head front
and centre, as a person's would be.

```
Attentive --(8 s with no activity)--> Idle        head returns to centre
Idle --(15-45 s quiet, allowed)--> LookingAround  one or two slow glances, then centre
LookingAround --(any activity or something near)--> Attentive, head to centre
any --(listening, speaking, recording, playing, camera live)--> Busy --> Attentive
Idle --(5 min quiet, on battery)--> Drowsy        sleepy face, dim screen; activity or USB wakes
```

- **Activity** is a touch on the screen, a top-sensor gesture, anything in
  proximity range, or a recognised command.
- **Looking around is allowed** only on the Face screen, when the battery is
  above 50 % or USB power is present (VBUS at the PMIC, or charging
  current), and when proximity reads clear. A glance is yaw 20-70 degrees
  either side, pitch 30-60, slow; the eyes lead the head. Each glance stores
  the proximity count for its 30-degree yaw sector, the seed of the spatial
  map.
- **Dance** (built 21 Nov, `core/Dance.cpp`): "dance", "dance for me",
  "lets dance", "start dancing" or "do a dance". Six move patterns on a
  430 ms beat (side to side, headbang, diagonal, shimmy, wide sweep, box
  step) changing every eight beats, faces cycling happy/alert/curious, LED
  colour flashes on the beat and a shout every three seconds ("Yeah!",
  "Dance!", "Let's go!" ...). Runs until attention is raised, ignoring it
  for the first five seconds, with a 60 s cap. No full spins yet.
- **Attention** from every source (top tap, face-centre tap, close approach)
  goes through one handler. Proximity drives a continuous reaction: eyes
  widen, pupils dilate and the body LEDs fill as something approaches;
  notice band from ~20 cm freezes a look-around with a questioning face;
  attention at ~12 cm. Thresholds are counts above a tracked baseline.
- **Expressions and phrases** (built 21 Nov). Resting expression per state:
  neutral when idle, attentive or busy; curious while looking around; sleepy
  when drowsy; happy while dancing. Short spoken remarks, never closer than
  six seconds apart and never the same line twice running:

  | Event | Examples | Chance |
  |---|---|---|
  | boot | "Hello. I am Skylar." | always |
  | something noticed for 1.2 s | "Oh?", "Who is there?" | once per 25 s |
  | starting a look-around | "Anything new?", "Just looking around." | 35 % |
  | listening window, no command | "Okay.", "Maybe later." | 60 % |
  | going drowsy / waking | "Getting sleepy." / "I am awake." | always |
  | idle for 4-8 minutes | "Still here.", "Quiet today." | 60 % |
  | USB connected / removed | "Ah, power." / "On battery now." | always |
  | battery under 20 % | "My battery is getting low." | once |

  **Mute** (Face screen button) silences all speech, including command
  replies and dance shouts; everything else carries on. Skylar's own
  remarks do not count as "busy", and attention cuts a remark short so the
  mic can open.
- **Sleep** (built 21 Nov). "Go to sleep" or "good night skylar", or ten
  minutes drowsy on battery: a good-night line, head bows to centre and
  down, eyes close with drifting z's, screen nearly off, LEDs dark, servo
  power cut after 3.5 s. No movement, remarks or proximity reaction while
  asleep. A tap on the head, any touch on the screen or a close approach
  wakes it (and only wakes it; the next tap opens a listening window).
- **Voice command phrase rules**: three syllables or more, and no two
  phrases one word apart. "start recording"/"stop recording" and "hello
  there"/"louder" were confused, so stop is now "stop talking"/"be quiet",
  volume is "speak louder"/"speak up"/"volume up" and "speak
  quieter"/"volume down" in steps, and bare "record" and "dance" are gone.
  "Look around" runs three glances on request. Photos click like a shutter.
  Serial `H:<id>` injects a command for testing.
- **Moved and turned** (built 22 Nov). Picked up or pushed: alert face and
  a remark ("Whoa.", "Careful."); if asleep it wakes. Rotated on its base by
  20 degrees or more: curious face, a remark, and the proximity memory is
  cleared. Skylar's own head movement does not count.
- **Interview** (rebuilt 22 Nov, `core/Interview.cpp`). Skylar photographs
  the interviewer, then says "Interview will start in thirty seconds. Turn
  my body to face your guest." and counts down aloud every five seconds,
  with the number on screen. All senses are suspended for this: touch on the
  head, proximity, and being moved are ignored, and only the on-screen stop
  button cancels. At zero it says "Interview commencing", photographs the
  guest, turns 90 degrees and tips its face straight up in one move so one
  microphone faces each person, and records in stereo into a `-interview`
  session until stopped by button, tap or approach. It then returns to
  centre. (A first version turned itself round by gyro; the moves were
  unreliable in use and were dropped.)- **Stopping a recording**: a tap on the head or a hand close in, after the
  first two seconds, on any screen.
- **Side buttons**: the middle pair changes screen; top and bottom belong
  to the current screen. Chain: Face, Recorder, Interview, Camera, Archive,
  Transcribe, Settings, Help, Log.
- **Help** screen: scrollable summary of touch, voice and behaviours;
  "show me help", "what can you do", "explain yourself", "help me please".
- Voice additions: mute ("be quiet", "mute your voice"), unmute ("you can
  speak now", "talk to me again"), "play the recording", "show the last
  photo", "open the camera / recorder / archive / settings / interview",
  "start an interview". 45 phrases; detection threshold 0.02.
- **Field-test changes (24 Nov).**
  - Proximity remarks ("Oh, hello you.") only happen on the Face screen; on
    other pages a hand near the screen is someone using it. Approach
    attention was already Face-only; stopping a recording by approach stays.
  - **Settings page**: volume slider (speech, playback, tones, clicks), a
    microphone gain slider for recordings (x1 to x8), a clock setter (tap a
    field, then + or -; writes the RTC) and battery level with charging
    state, voltage and current. Volume, gain and dance settings persist in
    flash. Network and API keys get their own page (the "Network" stub).
  - **Look-around photos**: at most one every four minutes, taken at a
    glance when nothing is close, saved as `/skylar/images/look_*.jpg`.
  - **Voice with character**: all remarks and replies rewritten as reactions
    ("Interesting.", "Hmm.", "Well well." while looking; "Nighty night."
    going to sleep), so the local personality and a later cloud speech agent
    feel like the same creature.
  - **Dance page**: start and stop by touch, speed slow/normal/fast, voice
    on or off. Starting from the page switches to the Face.
  - **Interview**: countdown is 12 seconds from the end of the announcement,
    with spoken counts at 10 and 5.
  - **Head by voice**: "tilt your head up/down", "look up/down a little"
    (8 degrees, and it becomes the resting pitch), "turn your head
    left/right", "look to the left/right" (15 degrees, Skylar's own left
    and right). 54 phrases; detection threshold 0.015.
- Still to design together: richer low-battery behaviour.

Voice commands (MultiNet7 English, custom phrase list) in Listening: start
recording, stop, take a photo/picture, look at me, look around, what time is
it, go to sleep, louder/speak up, quieter, show your face, show the log, and
the greetings hello/hi/hey skylar and hello there. *Built 17 Nov: a tap
opens a 10 s window; "speak now" appears after ~1 s; the recogniser is fed
at 70 % real time from a deep buffer (the model needs a whole core), so a
command lands about 3 s after it is spoken. Four for four live. Speak from
normal desk distance; within 10 cm the mics overload.*
## 6. Gimbal and spatial model

- Pitch: BSP range 0 to 90 degrees; Skylar clamps to 5 to 85. The resting
  pitch is whatever a person last set, because Skylar may sit on a desk, a
  tripod or a robot base: a head swipe or hold, a touch on the top or bottom
  of the face, or moving the head by hand while Skylar is at rest (held 1.5 s
  at least 6 degrees from where it was sent). Looking around, dancing,
  sleeping and the interview pose never change it; glances are taken around
  it. It is saved after five stable seconds and restored at boot. A vision
  method (face finding) may replace this later.
- Yaw: unrestricted. Position moves inside the BSP window, velocity rotation
  beyond it, and a software heading estimate fused with the BMM150 compass
  and BMI270 gyro. When the compass and the estimate disagree beyond a
  threshold (someone turned the whole robot), the proximity map is marked
  stale and a look-around is scheduled.
- Manual: swipe the top sensor front to back = look up a little, back to
  front = look down a little; press and hold the top sensor (600 ms) = look
  down a little as a reliable fallback, since back-to-front swipes only land
  about half the time (see hardware notes); a touch on the face panel moves
  the head toward it: up to 30 degrees of yaw at the side edges and 15
  degrees of pitch at the top and bottom edges, nothing within the centre.
  Touch-driven yaw stops at detents (centre, 90 degrees either side) rather
  than crossing them; the next touch continues past.
- Proximity map: a ring (or coarse sphere) of cells keyed by heading and
  pitch, each holding last proximity count and timestamp. Updated live in
  the facing direction, decayed with age elsewhere. LookingAround sweeps to
  refresh it. On attention Skylar checks the map for the nearest recent
  reading to decide whether it is roughly facing the person.
- Servo torque is released when idle (BSP auto release) to save power and
  allow hand positioning; a manual move is detected through angle sync.

## 7. SD card layout

```
/skylar.json            keys, provider choice, wifi list, device name
/skylar/
  prompts/              assistant system prompts and tool descriptions
  voice/                recorded phrase WAVs, Pico language data
  recordings/YYYY-MM-DD/HHMMSS/   audio.wav, grab_NNN.jpg, transcript.txt
  images/YYYY-MM-DD/    photos, caption sidecar .txt
  index/                archive index (one line per item, tags, captions)
  memory/               conversation summaries, facts Skylar keeps
  map/                  last proximity map and home heading
  log/                  daily activity logs
```

The card is FAT32 and readable on a PC, so everything is plain files.

## 8. Firmware architecture

- PlatformIO, Arduino core 3.3 (espressif32 8.x), `m5stack/M5StackChan`
  BSP on `M5Unified` / `M5GFX`, `ArduinoJson`, `IRremoteESP8266`,
  `M5Unit-NFC` (pulled by the BSP), ESP_SR from the core.
- Partition scheme `esp_sr_16`: two 3 MB OTA app slots, 6 MB SPIFFS,
  3.9 MB model partition for MultiNet. Models flashed once per toolchain.
- Tasks: UI (display and touch, core 1), Motion (BSP task), Audio capture
  (mic to ring buffer, feeds recorder, MultiNet and the online agent),
  Audio playback, Sensors (IMU, compass, proximity, battery), Network
  (Wi-Fi, WebSocket agent, HTTP), Log.
- A single `Context` struct holds tier, state, heading estimate, battery,
  and is the only thing screens and the state machine read.

## 9. Not in scope for the first build

NFC and IR (hardware works, no use case yet), BLE, OTA updates, multi-user.

## 10. Hardware mods under consideration

- **Pop filters over the mic ports.** The MEMS mics overload to full scale
  when spoken to within ~10 cm, and plosives at normal distance show as
  spikes. A small foam or mesh windscreen over the two mic ports on the
  CoreS3 front would tame both. Check that it does not cover the LTR-553
  proximity window or the camera.

## 11. Open research

- Confirm esp-picotts builds in the Arduino environment and how long a
  sentence takes to synthesise on the S3.
- Measure servo current at the INA226 during fast yaw to size idle policies.
- Test MultiNet7 accuracy with the ES7210 stereo mics and a custom command
  list of about 15 phrases.
- Check whether the FT6336 reports touch while the camera is streaming
  (shared I2C bus load).
