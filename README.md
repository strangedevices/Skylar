# Skylar

An audio and imaging personal companion ("Oni") built on the M5Stack StackChan
with custom firmware. Fall-forward design: always useful standalone, and more
capable whenever it can reach the internet.

**On its own** Skylar has a face with a personality, voice commands, local
speech, a recorder, a guided stereo interview, a camera, an archive, a dance,
and behaviours driven by touch, proximity and movement.

**Online** (Wi-Fi, typically a phone hotspot) it becomes a conversation:

- **A voice agent** (ElevenLabs Conversational AI). The talk button or a hand
  close to the face opens a conversation; everything the local voice commands
  can do, the agent can do when asked.
- **A memory** on the SD card: who it lives with, notes and places it is asked
  to keep, and a summary of each conversation. Reviewed, deleted and purged on
  the Memory page.
- **Eyes.** A second, text-only agent on an image-capable model describes
  photos in words, so "what can you see?" gets an answer and look-around photos
  become things it remembers seeing.
- **One voice.** Its stock phrases are fetched once in the agent's voice and
  kept on the card, so the offline and online Skylar sound alike.

- **Transcripts.** Each recording and interview is written out as text beside
  its audio (ElevenLabs Scribe), split by speaker, and the agent can read the
  last one back or sum it up.

**From a phone or PC**, Skylar serves its own control page: pick a screen and
press its buttons, browse photos and recordings, read transcripts, edit the
profile and tidy the memory. Scan the QR code on the Network page ("web app"),
or run `pwsh scripts/web.ps1` to use it over the USB cable with no network.
The address carries a code that changes at every start-up; it is plain HTTP,
for networks you trust.

Not built yet: a USB tether to a host program, a second voice provider, and
on-device vision. See `docs/spec.md`.

## What leaves the device

Nothing, until a Wi-Fi network and keys are put in `/skylar.json` on the card.
With them, and only while online:

- microphone audio goes to ElevenLabs during a conversation, and ElevenLabs
  keeps its own record of each conversation;
- what Skylar remembers (the profile, notes and the last summary) is sent to
  the agent at the start of each conversation;
- photos go to the eyes agent when Skylar is asked what it sees and, unless
  switched off (`E:bg:0` on the serial console), for each look-around photo;
- each new recording goes to ElevenLabs to be transcribed, unless switched
  off (`S:auto:0`); older recordings only when asked for.

Photos, recordings, transcripts and the profile stay on the card and are never
part of this repository.

## Hardware

M5Stack StackChan (SKU K151) with a CoreS3 head and a microSD card. Optional:
an M5Stack ToF unit (VL53L0X) on PORT.A, mounted on the head facing forward.
With it, approach and noticing work from measured distance; without it they
use the head's infrared proximity sensor, which does not work in daylight.

## Layout

- `docs/spec.md` - what Skylar does and what comes next.
- `docs/hardware.md` - the hardware, pin maps, the serial console, and the
  measured findings behind the engineering choices. Read it before touching
  audio, listening, motion or the network code.
- `docs/vision-feasibility.md` - can local vision models be part of Skylar? Measurements and a recommendation.
- `docs/skylar.example.json` - template for `/skylar.json` on the SD card.
- `firmware/skylar` - the firmware.
- `agent/` - the voice agent as files: its prompt, settings and the three
  tools the firmware answers (`skylar_action`, `skylar_memory`, `skylar_eyes`).
  `agent/eyes/` is the second agent that describes photos.
- `scripts/` - PowerShell 7 scripts that deploy `agent/` to ElevenLabs and
  talk to the robot's memory over USB (below).
- `firmware/lib/picotts` - PlatformIO wrapper for the SVOX Pico engine.
- `firmware/third_party/esp-picotts` - git submodule (DiUS, Apache 2.0).
- `firmware/hello`, `firmware/bench-*` - bring-up and bench sketches kept as
  reproductions of the findings in the hardware notes:

  | Sketch | What it shows |
  |---|---|
  | hello | display, speaker, SD, I2C scan of head and body |
  | bench-yaw | servo yaw feedback and its dead zone |
  | bench-audio | microphone corrupted while the speaker runs |
  | bench-duplex | microphone and speaker on one shared I2S port, and how loud Skylar's own voice is in its microphones |
  | bench-touch | top touch sensor phantom presses |
  | bench-tts | Pico text-to-speech timing |
  | bench-camera | camera sharing the internal I2C bus |
  | bench-prox | proximity calibration; VL53L0X on PORT.A |
  | bench-vision | on-device face, person and hand detection with ESP-DL; see `docs/vision-feasibility.md` |

## Building

```
git clone --recurse-submodules <this repo>
cd firmware/skylar
pio run -t upload
```

The ESP-SR speech models are flashed once per toolchain to the model
partition (the path is inside the PlatformIO framework package):

```
pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 --port COM4 write_flash 0xC10000 <framework-arduinoespressif32-esp32s3-libs>/esp_sr/srmodels.bin
```

The upload port is set to COM4 in the `platformio.ini` files and is the default in the scripts (`-Port`);
change it to your own. The scripts are PowerShell 7 and were written on Windows. An SD card is
expected; Skylar creates its `/skylar` folders on first use. That is all the
local mode needs.

## Going online

1. **The card.** Copy `docs/skylar.example.json` to the card as `/skylar.json`
   and fill in the Wi-Fi networks (2.4 GHz only), an ElevenLabs API key and
   the voice agent's id. The border turns green when Skylar is online.
2. **The voice agent.** Create an agent in the ElevenLabs dashboard, then copy
   `agent/elevenlabs.env.example` to `secrets/elevenlabs.env` (ignored by git)
   with the key and that agent's id. From then on the agent is edited here:

   ```
   pwsh scripts/agent.ps1 status     what differs from the live agent
   pwsh scripts/agent.ps1 deploy     push agent/ to it (live at once)
   ```

   `deploy` sets the prompt, model, voice and turn-taking from `agent/`, and
   creates the three tools. The list of actions comes from the firmware source,
   so the two cannot drift. `agent/agent.json` names the voice and model this
   Skylar uses; change them to your own.
3. **Eyes** (optional).

   ```
   pwsh scripts/eyes.ps1 create      make the second agent on your account
   pwsh scripts/eyes.ps1 send        give its id to the robot on the serial port
   ```

4. **Who it lives with** (optional). Copy `agent/profile.example.md` to
   `secrets/profile.md`, fill it in, and send it:

   ```
   pwsh scripts/memory.ps1 push      the profile, typed so names are right
   pwsh scripts/memory.ps1 list      conversations it remembers
   ```

Conversations use the ElevenLabs account's paid minutes.

## Licences

This repository's own code and documents are under the MIT licence (see
`LICENSE`). Parts that come from elsewhere keep their own terms:

- `firmware/skylar/src/core/sr/sky_sr.c` is a modified copy of a file from
  arduino-esp32's ESP_SR library (Espressif). Its original notice, "Unlicense
  OR CC0-1.0", is kept at the top of the file.
- The Pico speech engine is DiUS's esp-picotts (Apache 2.0), a git submodule,
  with SVOX's language data. `firmware/lib/picotts/src/esp_picotts.c` is an
  adapted copy of one of its files, with its notice kept.
- Fetched by PlatformIO at build time, each under its own licence: M5Stack's
  M5StackChan, M5Unified and M5GFX, ArduinoJson, and pololu's VL53L0X.
- ElevenLabs is a paid service with its own terms; nothing of theirs is in
  this repository.
