# Skylar hardware: M5Stack StackChan (SKU K151)

The hardware, and a dated log of what was measured and learned while building
on it. **It is a log, not a manual:** entries are in the order things were
found, and a later entry often corrects an earlier one (the earlier one is
left as written, since the wrong turn is part of the finding). For what
Skylar does today, read [spec.md](spec.md); for the current serial commands,
the "Serial console" section here.

Verified on the bench 16 Nov 2026 with the `firmware/hello` bring-up sketch.
The device appears as an ESP32-S3 native USB serial port (VID 303A PID 1001);
the examples here use COM4.

## What the unit is
A StackChan is a CoreS3 head on a motorised body. Ours is a **full CoreS3**
(camera answers on I2C 0x21), not a CoreS3 SE. Everything the CoreS3 has is
available, plus the body below.

### Head (CoreS3)
| Part | Detail |
|---|---|
| MCU | ESP32-S3, dual Xtensa LX7 at 240 MHz, 16 MB flash, 8 MB PSRAM (both confirmed) |
| Radio | Wi-Fi 2.4 GHz b/g/n, BLE 5 |
| Display | 2" IPS 320x240, ILI9342C (units from Aug 2026 ship ILI9342E, needs M5GFX >= 0.2.27) |
| Touch | FT6336U capacitive multi-touch |
| Camera | GC0308, 640x480, 0.3 MP |
| Mics | dual, ES7210 codec over I2S |
| Speaker | 1 W, AW88298 I2S amp |
| Sensors | BMI270 6-axis IMU, BMM150 magnetometer, LTR-553 light/proximity, BM8563 RTC |
| Power | AXP2101 PMIC, AW9523B GPIO expander |
| Storage | microSD (confirmed, card present) |

### Body
| Part | Detail |
|---|---|
| Servos | two SCS0009 serial bus servos: yaw 360 deg continuous with feedback, pitch 90 deg (keep 5..85 deg, stalling can damage it) |
| Servo bus | UART1, TX G6, RX G7, 1 Mbps half duplex |
| LEDs | 12 x WS2812C RGB in two rows, data via PY32L020 expander IO14 |
| Touch zones | three-zone top panel, Si12T |
| IR | transmitter G5, IRM56384 receiver G10 |
| NFC | ST25R3916 |
| Battery | 550 mAh with INA226 monitor; PMIC reports ~98 % |
| Ports | PORT.A I2C (G1 SCL, G2 SDA), PORT.B GPIO/ADC (G8, G9), PORT.C UART (G17 TX, G18 RX) |
| USB | USB-C on body and head; both carry data, body port recommended |

## I2C map (internal bus, SCL G11 / SDA G12), as scanned
| Addr | Device | Where |
|---|---|---|
| 0x21 | GC0308 camera | head |
| 0x23 | LTR553 light/prox | head |
| 0x34 | AXP2101 PMIC | head |
| 0x36 | AW88298 amp | head |
| 0x38 | FT6336 touch | head |
| 0x40 | ES7210 mic codec | head |
| 0x41 | INA226 battery monitor | body |
| 0x50 | ST25R3916 NFC | body |
| 0x51 | BM8563 RTC | head |
| 0x58 | AW9523 expander | head |
| 0x68 | Si12T touch zones | body |
| 0x69 | BMI270 IMU | head |
| 0x6F | PY32L020 IO expander (servo power VM_EN on IO1, LED data on IO14) | body |

The body shares the head's internal I2C bus; M5Unified's `M5.In_I2C` reaches
all of it.

## Pins to keep clear
G6/G7 (servos), G5/G10 (IR), G11/G12 (I2C), G13/G14/G33/G34/G0 (I2S audio),
G35/G36/G37/G3/G4 (LCD + SD SPI), G15/G16/G38..G42/G45..G48 (camera).
Free for expansion: the three Grove ports only.

## Software landscape
- `m5stack/M5Unified` 0.2.29 (verified build) and 0.3.0; `M5GFX` 0.3.0.
- `m5stack/M5StackChan` 1.1.1 on the PlatformIO registry: official BSP
  (servos, LEDs, touch zones, IR, NFC, battery). This is what Skylar uses.
- `mongonta0716/stackchan-arduino` 0.0.9: community library from the
  original Stack-chan ecosystem (Avatar face etc.).
- Factory firmware source: https://github.com/m5stack/StackChan (device,
  remote, app, server). BSP: https://github.com/m5stack/StackChan-BSP.
- Zephyr has a maintained `m5stack_stackchan` board target.

## Build settings that work
See `firmware/hello/platformio.ini`: espressif32@^8.0.0, board
m5stack-cores3, `board_build.arduino.memory_type = qio_qspi`,
default_16MB partitions. Cold build + flash 75 s, warm 27 s.

## Serial testing rules
Open COM4 with DTR and RTS off (asserting them drops the board into the
bootloader). Wait 3-4 s after an upload. USB CDC drops early boot lines if the
host is not connected, so bring-up output is also repeatable on demand
(`i` rescans I2C, `b` beeps).

Sources: M5Stack K151 docs, Zephyr board docs, CNX Software (Jan 2026).

## Bench results (16 Nov 2026)
- Yaw feedback: valid over -128..+128 deg only; ~104 deg dead zone of junk
  readings (clamped +/-1280, 0, ~45-57). rotateYaw(300) turns ~125 deg/s.
  rotateYaw(+v) decreases the reported angle. Sketch: `firmware/bench-yaw`.
- Full duplex: WRONG on first reading. M5.Mic.record() returns data while
  the speaker runs, but it is full-scale garbage (RMS ~19000, clipped,
  ~6000 zero crossings/s in a quiet room). With the speaker stopped the mic is
  clean. Mic and speaker are exclusive on the CoreS3 under M5Unified 0.3.0;
  `firmware/bench-audio` is kept as the reproduction.
- BSP build pulls M5Unified 0.3.0, M5GFX 0.3.0, IRremoteESP8266 2.9.0,
  M5Unit-NFC 0.1.2, M5UnitUnified 0.6.5. Cold build 3.5 min.
- Pico TTS (esp-picotts, en-GB, -O2): ~0.95x real time, first audio 0.36 s
  for a short phrase, 1.5 s for a long sentence. 1.1 MB PSRAM work area.
  With default -Os it was only ~0.5x real time and audibly crackly (gaps between chunks); -O2 sounded clean to the ear. Sketch: `firmware/bench-tts`.

## Top touch sensor (Si12T) findings, 16 Nov 2026
- The BSP default sensitivity (low/3) reports phantom touches once the display
  is busy: weak (intensity 1) at brightness 128, strong (2-3) at 255, on all
  three zones at once. Minimal BSP sketch with a static screen was clean, so
  the cause is backlight and display current coupling into the capacitive
  sensing. Lower level number = more sensitive.
- low/4 is quiet at brightness 128 and gives only intensity-1 common-mode
  phantoms at 255. low/5 is silent everywhere but too deaf for a sliding
  finger. Skylar uses low/4 plus a rule that a click needs intensity >= 2.
- The BSP swipe detector needs each zone to start 30 ms after the previous
  one; a fingertip covers two zones at once, so it rarely fires. Skylar's
  `core/TopSensor.cpp` uses centroid travel across the press instead.
- Zone index 0..2 runs front to back; a front-to-back swipe gives positive
  travel ("forward") and is reliable. Back-to-front succeeds about half the
  time: the approaching hand lights the back zone first, it saturates and the
  sensor latches it for 2 or 4 s (its own hold timeout), and the slide across
  the other zones is not seen. Forcing fast scan mode (CTRL1 MS bit) did not
  change this. Keep the hand clear and land the finger before sliding.
- Hold detection (press > 600 ms with intensity >= 2, no travel) is reliable
  and is mapped to "look down" as the fallback for the back-to-front swipe.

## Camera and recorder findings, 16 Nov 2026
- M5Unified 0.3.0 drives the internal I2C through the IDF i2c_master driver
  on port 1. esp_camera_init with its own SCCB pins fails ("bus already
  acquired") and then corrupts the heap. Setting `sccb_i2c_port = 1` with the
  SCCB pins at -1 makes the camera share the existing bus handle: init 280 ms,
  QVGA RGB565 frames immediate, frame2jpg at quality 80 in 75 ms (~12-15 KB),
  and touch, PMIC and top sensor keep answering. No `In_I2C.release()`.
- Left streaming in the background while the face sprite pushes at 20 fps
  and the SD is being written, the camera loses lines ("FB-SIZE 138240 !=
  153600", FB-OVF). Skylar therefore inits, warms one frame, grabs, encodes
  and deinits for each still. A live view will need the face pushes paused.
- The FT6336 returned one corrupt touch (y=1999) during a camera init; the
  shell now drops out-of-range coordinates.
- Mic capture needs its own task: with the main loop blocked by camera init
  and SD writes, the two chunks M5Unified queues ran dry (7.1 s of audio from
  8 s). A core-0 capture task with a 24-chunk (1.5 s) ring and the main loop
  draining to SD gave 11.9 s from 12 s with zero drops. SD writes stay on the
  main thread because the card shares the display's SPI bus.
- First grab photo was correctly oriented and exposed for a lit room.

## Mic noise sources, 16 Nov 2026 (WAV analysis over serial)
- Speaker running => mic data is full-scale garbage. Half-duplex only.
- Servo power on, servos idle => a ~5 kHz "cricket" chirp, 0.6 s bursts every
  ~1.4 s at peak ~300 (quiet room floor ~70). With the face sprite pushes
  stopped the chirp becomes continuous, so it is tied to how the servo supply
  is loaded. Servo power off: bursts gone, floor RMS 26. Not caused by the SD
  writes, the capture ring, the top sensor, auto angle sync, torque release
  or the display. Skylar cuts servo power while recording.
- Servo torque held on adds low-frequency hum (peak ~1700).
- Method: dump a WAV from the card as base64 over serial (`X:<path>`) and
  measure peak, clipping, RMS and zero-crossing rate per 200 ms on a PC.

## Display crosstalk, 16 Nov 2026
- A bright block that changes quickly (the blinking eye) shows a faint column
  the block's width across the full screen height, only while it changes.
  Nothing is drawn there (frozen half-blink shows no column). Mid-cyan eyes
  (0x3E5F) and a 240 ms eased blink made it disappear. Keep large bright
  areas from snapping between states; fade or ease them.

## USB serial lag, 16 Nov 2026
- With the USB cable on a computer but no terminal reading the port, every
  Serial write on the native USB CDC blocks until its timeout (100 ms). A
  tap logged several lines, so the UI responded about a second late. On a
  power bank (no host) writes are dropped instantly and there was no lag.
  Fix: `Serial.setTxTimeoutMs(0)` at boot. Keep logging light in input paths.
- SD log: open/append/close per line cost 12 ms; keeping the file open and
  flushing once a second costs ~1 ms per line.
- Loop profile idle on the Face screen: 4 ms average, 33 ms worst (face draw
  8 ms + 240x238 sprite push 24 ms). BSP update 0.75 ms.

## ESP-SR and Pico on the CoreS3, 16 Nov 2026
- ESP-SR (MultiNet7 English quantised, AFE low-cost, VADNet, WakeNet9 "Hi ESP"
  loaded but unused) links 2.8 MB into the app: total app ~4.06 MB, so the
  firmware uses `partitions_skylar.csv` with one 5 MB app slot (no OTA) and
  the model partition at 0xC10000 where `srmodels.bin` (3.3 MB) is flashed
  once with esptool. SR init takes 1.3 s and 3.7 MB of PSRAM; 2.7 MB remains.
- The recognition layer is fed through `sr_start`'s fill callback from
  M5Unified's mic (16 kHz mono), not the Arduino I2S class. Commands are
  plain English strings; the layer converts them to phonemes.
- Task layout: SR feed+AFE on core 0 and detect on core 1, both priority 5;
  they starve the Arduino loop (priority 1) on whichever core it is on, so
  the loop runs at priority 6 and the face drops to 8 fps while listening.
  Pico runs on core 0 at priority 1 (below M5Unified's speaker task, which
  it starved at priority 5) and yields one tick every 40 ms so the task
  watchdog on core 0's idle task does not fire during long sentences.
- Speech first audio: ~1.0 s short phrase, ~1.8 s long sentence, with a 1 s
  pre-roll. Listening window: 8 s or the recogniser's own 5.8 s timeout.
- M5Unified mic `magnification` 16 turns the capture into full-scale garbage
  (peak 32768 throughout); 4 is clean. Extra gain for the recogniser is
  applied in Skylar's fill callback with 32-bit maths and clipping.
- MultiNet misses speech in the first second of a window: the AFE needs a
  noise baseline first. Replaying the same window audio with 1 s of silence
  prepended recognised it. Skylar cues "speak now" ~0.9 s after the mic opens.
  Debug tools at the time: recording each window to a WAV and replaying it
  through the recogniser in place of the microphone (now serial `Z` and
  `R:<path>`, see "Serial console").
- Only the first listening window after boot recognised anything: the Arduino
  ESP_SR layer never resets MultiNet, so a window that ends without a result
  leaves the model mid-detection and later windows time out mid-phrase.
  Skylar carries a prefixed copy of that layer (`src/core/sr/sky_sr.c`) that
  resets MultiNet on the detect task when command mode is entered (the reset
  must not race with detect()), plus a per-second trace. The feed is kept
  running with room-level noise between windows rather than paused.
- Replay from the card runs at about half real time because SD reads wait
  behind the display's SPI pushes; the recogniser still copes.
- Do not feed the front end synthetic noise between windows: its WebRTC noise
  suppression adapts to it and then mangles real speech ("what time is it"
  decoded as garbage after minutes of white-noise feed). With the feed paused
  between windows and MultiNet reset on each one, the same file recognises
  on every pass (prob 0.24-0.37). The model's decode of each window is logged
  at close ("sr: at close heard ...") for phrase tuning; `T:<x>` sets the
  detection threshold, `C:` lines edit commands, `R:<path>` replays a file.
- Two feed bugs made every live decode garbage: the front end asks for
  160-sample frames and the fill callback discarded the rest of each 512
  mic chunk (model got a third of the audio); and MultiNet7 needs ~33 ms per
  32 ms chunk on core 1, so a real-time feed overflowed the front end's ring.
  Fix: partial chunk consumption, and the feed is paced to ~70 % real time
  from a 14 s PSRAM ring that keeps draining after the mic closes. Result
  arrives up to ~3 s after the phrase; the control phrase now scores 0.49.
  The neural VAD is off (14 ms per chunk on the same core, not needed).
- Speaking within ~10 cm overloads the MEMS mics: a greeting spoken close
  captured as six seconds of full-scale noise. Normal desk distance is fine
  (peaks 8-10k at gain 4). Greeting phrases "hi skylar" and "hey skylar"
  score 0.40-0.57 on clean captures; bare "hello" is dropped (two syllables).
  Detection threshold set explicitly to 0.35.

## Proximity (LTR-553ALS), 21 Nov 2026
- Driven by register over the internal bus (part ID 0x92 at 0x86). Strongest
  setting: PS_LED 100 mA, 15 pulses, 50 ms rate. Flat palm calibration:

  | Distance | Count (median) |
  |---|---|
  | nothing | 26 |
  | 30 cm | 27 |
  | 20 cm | 42 |
  | 15 cm | 82 |
  | 10 cm | 185 |
  | 7 cm | 291 |
  | 5 cm | 700 |
  | 3 cm and closer | 2047 (saturated) |

  Useful range is therefore about 3 to 15 cm; 20 cm is barely above noise.
- The data high byte occasionally reads 0xFF (spikes near 1800): rejected,
  then median of 3.
- Ambient light at gain 1x reads 1-2 counts indoors; at 96x a dim evening
  room reads ~800. Bench sketch `firmware/bench-prox` has a guided on-screen
  calibration (`g`).
- VL53L0X on PORT.A answers at 0x29 through the Pololu driver on Arduino
  `Wire` (SDA G2, SCL G1), which coexists with M5Unified's internal bus. The
  unit tried appears damaged (missing cover, reads ~40 mm noise); parked.

## Rotation, IMU and stereo findings, 22 Nov 2026
- `Motion.rotateYaw(300)` turns at ~108 deg/s. `rotateYaw(0)` stops it
  within ~4 degrees. `Motion.stop()` does NOT stop a velocity rotation.
- A rotate command is ignored while a position move is still settling, so it
  is re-issued until the gyro shows the head turning.
- After a servo power cycle the servo is back in position mode but the BSP
  still believes it is in wheel mode and ignores rotate(). Sending a position
  hold (`moveYaw(current)`) first resynchronises it.
- Turns beyond the servo's +/-128 degree feedback window are measured with
  the head's gyro projected onto gravity (`core/MoveSense`): 177 and 267
  degrees achieved for 180 and 270 requested; unwinding returned 265 of 266.
- The same module flags being moved (sustained gyro > 25 dps or accel off 1 g
  by 0.3 for 250 ms; a tap is too short) and turned (integrated rotation
  about vertical >= 20 degrees), ignoring Skylar's own head motion.
- The top sensor gives false touches (intensity 2) while the servos drive the
  head to full pitch, so it is ignored during the interview set-up moves.
- Stereo capture: mic config `stereo = true`, `input_channel = input_stereo`,
  `record(..., stereo = true)`; array length counts int16 elements. The two
  channels are distinct (correlation 0.69 in a quiet room).

## RTC reads, 24 Nov 2026
- The BM8563 on the internal I2C bus returns an occasional corrupt read
  (about one a minute with the Settings page polling it), the same glitch
  seen on the LTR-553. It showed as the clock display flashing back to its
  unset values. `core/Clock` validates each read (ranges, and no jump of
  more than a year) and keeps the last good value; all time readers use it.

## Clean-up findings, 24 Nov 2026
- With the head tipped right back (the interview pose) the top sensor gives
  a steady stream of weak phantom touches, mostly intensity 1 and about one
  a second, occasionally intensity 2 lasting ~100-150 ms, even with the
  servos unpowered. Intensity 2 counts as a tap elsewhere, so during an
  interview recording only an intensity-3 (firm) tap stops it.
- The UI loop runs at priority 4, below the recogniser tasks, during a
  listening window. Closing a window from that priority with a backlog in
  the ring starved the loop for about five seconds (seen when record was
  pressed mid-window). `Listen::closeMic()` now takes priority 6 back first.

## Serial console
115200 baud on the native USB port. Open it with DTR and RTS off. Single
keys, or `KEY:argument` ended by a newline. `?` prints this list.

| Key | Action |
|---|---|
| `r` | dump the on-device activity log |
| `q` | status: state, clock, battery, proximity, gimbal, settings, log timings |
| `a` | raise attention |
| `g` | start or end a conversation with the online agent (paid minutes) |
| `K` | open a listening window |
| `H:<id>` | inject a voice command by id (order of `Listen::Cmd`) |
| `n` `p` | next / previous screen |
| `j` | look around now (from Idle) |
| `!` | dance |
| `f` | loop profiler report every 5 s, on/off |
| `t` | recogniser trace (feed and detect rates, decodes), on/off |
| `x` | top-sensor zone trace, on/off |
| `Z` | save every listening window to `/skylar/listen/win-NNN.wav`, on/off |
| `R:<path>` | feed that WAV to the recogniser instead of the microphone; `R:` alone restores the microphone |
| `C:<id>:<phrase>` `C:clear` `C:apply` `C:defaults` | edit the phrase list at runtime; phonemes are printed |
| `T:<x>` | MultiNet detection threshold |
| `A:<n>` `N:<n>` | proximity attention / notice thresholds, counts above baseline |
| `X:<path>` | dump a file from the card as base64 |
| `V:<from>\|<to>` | rename a file on the card |
| `D` | list the `/skylar` tree |
| `P:<50..200>` | pitch of the local voice, percent |
| `Y:<text>` | say this with the local voice |
| `I` `I:trace` | scan PORT.A and print the ToF distance; log distances |
| `G:<wav>` `G:text:<sentence>` `G:trace` `G:gate:1\|0\|x` | bench hooks for the agent: the next conversation hears a file, or a sentence turned into speech, in place of the room; log every message; force the close-talk gate |
| `E` `E:id:<id>` `E:bg:0\|1` `E:look[:question]` `E:last[:question]` `E:seen` | eyes: status, the eyes agent's id, background description on or off, describe a new or the last photo, what was seen |
| `S` `S:last` `S:<wav>` `S:auto:0\|1` `S:stop` `S:show` | transcription: status, transcribe, automatic on or off, stop, print the newest transcript |
| `M:<command>` | memory: `list`, `show:<stamp>`, `del:<stamp>`, `facts`, `delfact:<n>`, `note:<text>`, `place:<text>`, `profile`, `context`, `days`, `purge` |
| `W:op=...&name=value` | one web-page operation, answered as JSON (used by `scripts/web.ps1`) |

Tuning method that worked: switch on `Z`, speak the phrases, then replay the
captured windows with `R:` against edited phrase lists (`C:`) and thresholds
(`T:`), with `t` on to see what the model decoded.
- Field log, 24 Nov: phantom top-sensor touches also reach intensity 2-3 as
  the head is driven back from the interview pose, and registered as a hold
  and a swipe that moved the resting pitch. Senses stay suspended until the
  head is home; a hold needs intensity 3; a long weak press is ignored.
- Pressing an on-screen button shakes the robot enough to count as "moved",
  which woke Skylar the instant the sleep button put it to sleep. Wake
  triggers are ignored for four seconds after falling asleep.

## Wi-Fi, 25 Nov 2026
- The Wi-Fi stack adds about 620 KB to the app (4.06 to 4.68 MB). The app
  partition is now 10 MB (`partitions_skylar.csv`), leaving room for TLS,
  the voice agent and, later, vision. The speech model partition is unmoved.
- **Internal RAM: 211 KB free before the radio starts, 90 KB after joining a
  network.** This is the tight resource from here on. A TLS session wants
  roughly 40-50 KB of it. The vision models' ~150 KB dip while loading will
  not fit beside an active radio.
- Speech recognition, Pico speech, recording, the camera and the display all
  keep working while connected.
- Phone hotspot names carry a typographic apostrophe (U+2019, three bytes in
  UTF-8). A config typed with a plain apostrophe never matched. Names are
  compared with apostrophes and surrounding spaces normalised, and the
  network is joined by the name as broadcast. When nothing matches, the log
  lists what was in range and what was wanted, with lengths.
- Only 2.4 GHz networks are visible to the ESP32-S3. An iPhone hotspot needs
  "Maximise Compatibility" switched on.
- All network work (scan, join, DNS, NTP) runs in its own task. Log lines
  from other tasks are queued and written by the main loop, and the RTC is
  written from the main loop, because the SD card shares the display's SPI
  bus and the RTC shares the main loop's I2C bus.
- "Online" means the network has an address and a DNS lookup answers,
  rechecked every 30 s. A failed join backs off 15 s, 30 s, 60 s, 2 min.

## Full-duplex audio bench, 25 Nov 2026 (`firmware/bench-duplex`)
- **Full duplex works when the port is opened once.** I2S port 1 with a TX
  and an RX channel created together (`i2s_new_channel(&cfg, &tx, &rx)`,
  standard mode, 16 kHz, 16-bit stereo, MCLK G0 = 256 fs, BCK G34, WS G33,
  DOUT G13, DIN G14), the ES7210 and AW88298 set up over I2C with
  M5Unified's register values, `internal_mic` and `internal_spk` false. The
  mics return a clean signal while the speaker plays. The garbage seen
  before comes from M5Unified running the mic and speaker as two separate
  users of the port, not from the hardware.
- **The speaker is very loud in the mics.** Levels out of 32767, 1 kHz tone,
  noisier mic:

  | Mic gain | Room noise | Echo, tone at 500 | at 2000 | at 6000 | at 16000 |
  |---|---|---|---|---|---|
  | 33 dB (M5Unified's value) | 340 | 12300 | clips | clips | clips |
  | 15 dB | 43 | 1500 | 4200 | | |
  | 0 dB | 7.5 | 270 | 760 | 1950 | 3300 (+2000 distortion) |

  At the normal 33 dB gain the mics clip on anything above a whisper from
  the speaker. Listening during playback needs the gain near 0 dB (ES7210
  registers 0x43/0x44 = 0x10).
- **The echo is not linear**: 32 times the drive gives about 14 times the
  echo, and harmonic distortion reaches half the fundamental at full level.
- **Speech against echo**: a person speaking at desk distance measured about
  14 RMS (peaks 105) at 0 dB gain; the echo of a mid-level tone measured
  1950, with 250-400 of distortion products. The echo is roughly 44 dB above
  speech, and the part a linear canceller cannot remove is still 25 dB above
  it. **Voice barge-in is not practical on this hardware.**
- Consequence for the online voice agent: turn-taking. The uplink is muted
  (or the mic gain dropped and the audio discarded) while the agent speaks,
  and a tap or close approach interrupts. A shared duplex port is still
  worth adopting later because it removes the mic/speaker switch-over, but
  it means replacing M5.Mic and M5.Speaker throughout, so it is not a
  prerequisite for the first agent.
- The amp's enable line is AW9523 (0x58) register 0x02 bit 2. Configure the
  codecs after the I2S clocks are running.

## Online voice agent, 25 Nov 2026 (`core/Agent`)
- ElevenLabs agents over a secure WebSocket, using the IDF transports that
  the Arduino core already bundles (`esp_transport_ssl` + `esp_transport_ws`
  with the certificate bundle). No extra library. A private agent's signed
  URL is fetched first with `esp_http_client`.
- **Internal RAM is the limit.** 85 KB free online, 75 KB once the agent
  task exists, **27 KB with the TLS socket open, 16 KB at the lowest point
  of a 30 s conversation.** The core is built with two fixed 16 KB TLS
  record buffers allocated from internal RAM; that cannot be changed
  without a custom-built core. It works, but there is no margin: nothing
  else that needs internal RAM (a second TLS session, a vision model) can
  run during a conversation. Finding headroom is the next job.
- `esp_transport_ws_send_raw` masks the payload **in place**. A string
  constant as the buffer is a write to flash and a crash ("Dbus write to
  cache rejected"). Every outgoing message is built in RAM.
- With `propagate_control_frames` false, a WebSocket ping made the next read
  wait out its whole timeout, stalling the uplink for 2 s and dropping
  microphone audio. Control frames are now passed up and answered by hand.
- Audio both ways is `pcm_16000` (the agent's setting; checked from the
  server's first message). Microphone audio goes up as 64 ms chunks. Agent
  speech arrives much faster than real time (412 KB in 30 s), so it is
  decoded straight into a 30 s PSRAM ring, and `user_activity` is sent every
  2 s while it plays so the server does not think the user has gone quiet.
- Turn-taking on M5Unified's half-duplex audio: the microphone opens 0.7 s
  after the last agent audio has played, and closes when the next arrives.
- Serial `g` starts or ends a conversation (it uses paid minutes).
- The agent task's 12 KB stack is in PSRAM (`xTaskCreatePinnedToCoreWithCaps`),
  which lifts the steady figure with the socket open from 27 to 34 KB. A
  task with a PSRAM stack must never write to flash and cannot delete
  itself: it suspends and the main loop deletes it.
- The end of the agent's turn is taken from `is_final` on its last audio
  message, so the microphone opens about 0.1 s after playback ends, not
  after a 0.7 s guess.
- Local actions: the agent calls a client tool named `skylar_action` with one
  string parameter `action`. Head moves switch servo power on for about two
  seconds, then off again.

## Voice cache, 26 Nov 2026 (`core/VoiceCache`)
- Fixed phrases are fetched from ElevenLabs text-to-speech
  (`POST /v1/text-to-speech/{voice_id}?output_format=pcm_16000`, raw 16-bit
  mono) in the agent's own voice and model, read once per boot from the
  agent's settings, and kept as `/skylar/voice/<hash>.pcm`. About 3 s per
  phrase; 59 phrases filled in three and a half minutes.
- Speech plays the file when there is one: first audio after 0.15 s, where
  the local engine takes about 1 s. Lines built on the fly (the time) stay
  with the local engine.
- A fetch holds a TLS session, so internal RAM drops to about 22 KB while
  one is in flight. Fetching stops the moment anything else wants the audio
  path or a conversation starts, and the agent waits for the cache's
  connection to close before opening its own.
- The fetch task only fills a PSRAM buffer; the main loop writes the card
  in 16 KB slices.

## Internal RAM, 26 Nov 2026 (`core/Mem`)
Measured after each start-up stage (`ram:` lines in the log at boot): about
219 KB free once the board, card and config are up; Pico speech takes 9 KB,
speech recognition about 48 KB (now about 30 KB), the Wi-Fi driver 54 KB and
joining a network a few more.

| Free internal RAM | Before | After |
|---|---|---|
| Online, idle | 76 KB | 106 KB |
| Conversation open (one TLS socket) | 25 KB, lows of 8 KB | 87-92 KB |
| Free PSRAM, idle / in a conversation | 1.9 MB / 0.45 MB | 2.5 MB / 1.0 MB |

What changed:
- **The TLS library's allocator is replaced at start-up**
  (`mbedtls_platform_set_calloc_free`). The prebuilt core takes every TLS
  allocation from internal RAM, including two 16 KB record buffers per
  connection. Allocations of 1 KB or more now go to PSRAM: a connection
  costs about 11 KB of internal RAM and 36 KB of PSRAM, not 48 KB internal.
  No custom-built core is needed, which the earlier notes here assumed.
  Handshakes and conversations run as before.
- The three speech-recognition task stacks (18 KB) are in PSRAM. A replayed
  "what time is it" is still recognised with the same timing.
- A few fixed buffers (the agent's uplink message, the cached-phrase reader,
  the phrase table) moved from static internal RAM to PSRAM.
- The agent's speech ring and message buffer (1.3 MB of PSRAM) and the voice
  cache's download buffer (0.5 MB) are held only while in use.
- Not changed: the Wi-Fi driver's 54 KB. Arduino already selects dynamic
  buffers; the rest is fixed in the prebuilt libraries.

A second secure connection during a conversation now fits (about 11 KB),
which is what uploading a photo to the agent needs. The largest free
internal block is about 31 KB, so anything wanting one large internal
allocation is still limited by fragmentation, not by the total.

Seen once: right after a conversation ended, servo power coming back
registered as a tap on the head and started another conversation. Attention
is now ignored for 1.5 s after a conversation ends.

## Memory, 26 Nov 2026 (`core/Memory`)

What Skylar keeps between conversations lives on the card under `/skylar/memory`; the card is the
source of truth and the online agent is only handed copies.

- `profile.txt`: stable facts about the person. Typed on the PC in `secrets/profile.md` and sent with
  `pwsh scripts/memory.ps1 push`, so names are never transcribed. Never purged.
- `facts.txt`: one line per thing Skylar was told to remember, and per place ("we are at ..."). A place
  is believed for 48 hours. Never purged.
- `sessions/<stamp>.log`: one conversation, what each side said, taken from the `user_transcript` and
  `agent_response` messages already on the socket. A conversation in which nobody spoke is not kept.
- `sessions/<stamp>.sum`: its title and summary. ElevenLabs writes one for every conversation; it is
  fetched about 20 s after the end from `GET /v1/convai/conversations?summary_mode=include` (without
  `summary_mode` the list returns titles but empty summaries). Retried six times, and again on later boots.

When a conversation connects, the agent gets one `contextual_update` with the profile, the current
place, the notes and the last conversation's summary (about 0.7 to 2 KB; accepted without complaint).
It reaches the rest through a second client tool, `skylar_memory` (`remember`, `remember_place`,
`recall_sessions` with an optional `days_ago`, `recall_notes`).

Threads: the agent's network task only appends text to a PSRAM buffer; the transcript is written to
the card by the main loop when the conversation ends. The summary fetch runs in its own task (PSRAM
stack) and hands the text to the main loop to write, like the voice cache.

Serial, `M:<command>` (output between `--- memory ---` and `--- end ---`): `list`, `show:<stamp>`,
`del:<stamp>`, `facts`, `delfact:<n>`, `note:<text>`, `place:<text>`, `profile`, `context` (exactly
what the agent is told), `days`, `days:+`, `days:-` (purge age, 15-day steps, default 60), `purge` then
`purge:yes` within 30 s (conversations only), `fetch`, `adopt:<conversation id>`.
Long serial output must be fed at the rate the USB port takes it: with the non-blocking writes used
here, a single 700-character `println` lost everything after the first 256 characters.

## Agent uplink stalls, 26 Nov 2026

About one conversation in four connected, played the greeting and then went deaf: ElevenLabs' record
showed the agent hearing and answering, but nothing came back and the server dropped the line.
Per-conversation timing (logged as `agent: ping ... send max ... total ... slow ...` at the end of each)
showed every microphone message taking 100 to 400 ms to send in place of under 10 ms, for the whole
conversation. The network task spends its time blocked in send, so it barely reads either.

- Wi-Fi power saving was on. The radio now stays awake for the conversation (`WIFI_PS_NONE`, modem
  sleep again afterwards) and the socket has `TCP_NODELAY`. That removed the worst cases, not all: 3 of 10 were still slow.
- The uplink was pcm_16000, about 43 KB/s as base64. Slow conversations managed 18 to 27 KB/s. The agent's
  input format is now `ulaw_8000` (16 kHz to 8 kHz with a 1-2-1 low-pass, then mu-law): about 11 KB/s.
  14 of 14 conversations after the change had no send over 14 ms, and recognition of the test clip was unchanged.
  The firmware accepts either format; the agent's setting decides.
- Not explained: why only some conversations were slow. A 270 ms round trip (the server's `ping_ms`) did
  not predict it. Signal was -65 to -70 dBm in two slow ones, -32 to -41 in others.
- A phantom top tap about 2 s after a conversation ended (servo power returning) started a new one:
  attention is ignored for 4 s after a conversation ends.

Bench hooks: `G:<wav>` makes the next conversation hear a 16 kHz mono WAV from the card in place of the
room, 1.5 s after each time it starts listening (three times at most), so spoken conversations can be
tested unattended. `G:trace` logs every message received.

Internal RAM fell about 0.4 KB with every conversation (104 to 100 KB over ten). Two leaks in the
conversation task, both fixed: the task ends by suspending itself, so a heap string on its stack (the
signed address) was never destroyed, and `esp_transport_destroy` on the WebSocket layer does not destroy
the TLS layer under it. Ten conversations in a row now leave free internal RAM unchanged at 103 KB.

The top sensor's plain tap is no longer used. With nobody touching it, the log shows clicks of
intensity 2 lasting 240 to 360 ms a few seconds after servo power returns, and each one used to open a
conversation. Swipes and a firm hold remain. One phantom "swipe backward" (travel -1.00, 3 zones, 505 ms)
was also logged in the same conditions: swipes are more resistant, not immune.

## ToF range sensor on PORT.A, 4 Dec 2026 (`core/Range`)

Field finding: the LTR-553 proximity count is useless in outdoor light, and carried about it fires
on anything that passes. An M5Stack ToF unit on PORT.A scans as 0x29 with model register 0xC0 = 0xEE:
a VL53L0X. `core/Range` drives it with the pololu library on `Wire` (G2 SDA, G1 SCL, 400 kHz, 20 ms bus
time-out), continuous mode with a 33 ms budget, polled without waiting: about 20 readings a second.
On the bench it read 350 to 360 mm to a fixed surface, within about 5 mm reading to reading. Range status
11 is a valid distance; anything else is treated as nothing in range. With no sensor fitted nothing changes.
Serial: `I` scans the port and prints the latest distance, `I:trace` logs readings.
Not yet used for attention, and not yet tried outdoors (the VL53L0X is also infrared, 940 nm: expect a
shorter range in sunlight, not none).

"Lock" (4 Dec): the Face button that muted speech now also switches the proximity reactions off.

With the sensor fitted, approach (120 mm for 250 ms, re-arm past 180 mm), noticing (200 mm) and the face and LED level (from 250 mm)
come from the ToF distance and the infrared count is ignored; a reading that stays within 20 mm for a minute is treated as
furniture. Confirmed on the bench by hand, 4 Dec. The check for the sensor is made once at start-up.

## Eyes: photos into words, 5 Dec 2026 (`core/Eyes`)

Skylar "sees" through a second ElevenLabs agent ("Skylar eyes", `agent/eyes/`, `scripts/eyes.ps1`): text-only,
on an image-capable model (gemini-3.5-flash-lite to start). The voice agent's own model (deepseek-v41-flash)
cannot take images: an upload to one of its conversations is refused with "File uploads are not supported by the
current language model". `GET /v1/convai/llm/list` says which models can (`supports_image_input`).

One photo is one short conversation: signed address, WebSocket, wait for the conversation id,
`POST /v1/convai/conversations/{id}/files` (multipart, field `file`) for a `file_id`, then a `multimodal_message`
`{"text":{"type":"user_message","text":...},"files":[{"type":"file_input","file_id":...}]}`, and the
`agent_response` that comes back is the description. About 6 s end to end for a 12 KB QVGA JPEG, with two
secure connections open at once (the socket and the upload). Six of seven requests on the bench worked; the one
that failed timed out in the upload while the camera was starting for a look-around photo. A background
request that fails is tried once more.

Descriptions are kept in `/skylar/memory/seen/<photo time>.txt` (the photo's path, then the words), age out with
the conversations, and the latest is in what the voice agent is told on connect. Look-around and snapped photos
(`/skylar/images`) are described in the background when online and idle, at most one a minute; recorder session
grabs are not. The voice agent asks through the `skylar_eyes` tool (`look_now`, `last_photo`, `recently_seen`,
optional `question`); the answer is sent when the description arrives, so the tool allows 25 s.

Photos leave the device for this. Nothing is sent until an eyes agent id is set (`E:id:<id>`, kept in flash;
`scripts/eyes.ps1 send`), and `E:bg:0` stops background description. Serial: `E` status, `E:look[:question]`,
`E:last[:question]`, `E:seen`.

Eyes in a conversation, 5 Dec: the first attempts failed with "JPG buffer malloc failed". PSRAM free with a
conversation open was 446 KB: the bench replay clip (384 KB) and the eyes photo buffer (200 KB) were held for
good. Both are now sized to what they carry and released after use (639 KB free in a conversation with a
description in flight). A look-around photo taken while a network job ran lost every frame (`cam_hal: FB-SIZE: 0`),
so look-around photos now wait for the eyes, the voice cache and the summary fetch to be idle. About one upload
in six gets no reply within the time-out, cause unknown; it is sent once more (8 s each), and the log says
whether it failed connecting, sending or waiting.
Spoken test (clip made from text with `G:text:<sentence>`, then `g`): "what can you see right now?" led to
`look_now`, a description 5.4 s later, and the agent saying it. Speech from a radio in the room ran into the
transcript and held the turn open for 18 s: the server waits for the talking to stop.

## Transcription, 6 Dec 2026 (`core/Scribe`)

Recordings are transcribed by ElevenLabs Scribe (`POST /v1/speech-to-text`, multipart, `model_id=scribe_v3`,
`diarize=true`). Bench findings:

- **mu-law is enough.** A WAV with format tag 7 (mu-law, 8 bits, 16 kHz) is accepted and gave the same
  transcript as 16-bit PCM at half the bytes, so the file is converted as it is read: 16 KB for each second.
- **Upload speed** from the device over the phone hotspot: 45 to 60 KB/s. A 64 s recording went up in 21 s and
  the text came back 1.4 s after the last byte; a 56 s interview took 16 s in all.
- **The reply is mostly per-word timing**, about 530 bytes for each second of audio even with
  `timestamps_granularity=none` (the `words` array still comes). It is never held: each word object is picked
  out of the stream as it arrives, so a long recording needs no large buffer. A change of `speaker_id` starts a
  new paragraph with the time.
- **Interviews must not be sent as two channels.** `use_multi_channel` treats each channel as one speaker, but
  the two microphones are a few centimetres apart and both hear both people: a 56 s test came back as 303
  paragraphs, every word twice ("Left: Source / Right: source / Left: the / Right: the"). The channels are
  mixed to one and the speakers told apart by voice: the same recording gave 2 paragraphs.
- The card belongs to the main loop, so it reads and converts 32 KB of the file at a time and hands each
  piece to the network task.

Each new recording is transcribed when Skylar is next online and not recording (`S:auto:0` stops that);
recordings already on the card are sent only when asked for (a tap on the Archive page, `S:<path>`, or the
agent's `last_recording`). Serial: `S` status, `S:last`, `S:<wav path>`, `S:show`, `S:stop`.
"The newest recording" prefers dated folders: ones made while the clock was unset ("undated") sort first.

## RTC reads, again, 6 Dec 2026

The first guard (24 Nov) took any reading in a plausible range and within a year of the last good one. That
was not enough: after two weeks the card held daily log files, two photos, three descriptions and one
conversation dated 2027 (and one log line dated 2027-06-01). A wrong bit in the year is still a valid date,
and anything stamped in that quarter second kept it. The conversation then sorted as the newest for good.

`Clock::now()` now takes a reading only if it agrees, within 3 s, with the last good reading plus the time
elapsed by `millis()`. One that disagrees is held until two more agree with it: a real change (the clock set
by hand or from the network) does, a glitch does not. The same rule covers start-up, when there is nothing to
compare with. The rejected count in the `q` status rises by about one a minute.
Serial `V:<from>|<to>` renames a file on the card; it was used to put the misdated files back in 2026.

## Close talk, 6 Dec 2026

Field finding (a hackathon hall): with a lot of talk in the background the agent mishears, and waits for the
room to go quiet before it answers; on the bench a radio held a turn open for 18 s. People lean in when it is
loud. So the conversation has a gate: a finger on the face, or something within 25 cm of the range sensor
(32 cm to leave; the infrared "noticed" level on a unit without one). Once the gate has been open for a second
while Skylar listens, the rest of that conversation is close talk: the microphone audio is replaced by silence
while the gate is shut (after a 0.4 s tail), so the server hears a clean end of turn and nothing from the room.
The bar reads "lean in or touch to talk" while it is shut. A conversation in which nobody comes close is
unchanged, and a hand waved to start one does not count (Skylar is not listening yet).
Bench check with the gate forced over serial (`G:gate:1`, `G:gate:0`, `G:gate:x` for the sensors): the question
replayed with the gate open was heard and answered; with it shut, a repeat that had just begun was cut after
"Hey, Skylar" and neither the next repeat nor a radio in the room reached the agent in 24 s.

## Web control page, 6 Dec 2026 (`core/Web`, `skylar_web.html`, `scripts/web.ps1`)

Skylar serves one page for the jobs a 2" screen is poor at: the archive, the memory, the profile.

- `GET /skylar?id=<token>` is the page: one file, about 16 KB, no outside scripts, fonts or images, built into
  the firmware (`board_build.embed_files`). `POST /api` takes form fields `id`, `op` and the operation's own and
  answers JSON. `GET /file?id=&p=` serves a photo, recording or transcript from `/skylar/images` and
  `/skylar/recordings` only, with byte ranges and at most 256 KB a request (the browser asks for the next).
- The token is 16 random hex digits made at each start-up. The address with the token is on the Network page
  as a QR code ("web app" button). Without the token every request is refused. It is plain HTTP on the local
  network.
- The server is the Arduino `WebServer`, served from the main loop, one request at a time: the card is only
  ever touched by the main loop, and a request can stall it for as long as it takes (a 256 KB slice of a
  recording is the worst). Large files are refused during a conversation.
- Remote tab: pick a screen, press its own four buttons as it labels them at that moment. Archive: photos,
  recordings (play, transcript or transcribe, delete). Memory: profile editor, add a note or place, the
  timeline with delete, purge. Status: the status lines and the last 25 log lines.
- Every operation is also `W:op=...&name=value` on the serial console, and `scripts/web.ps1` serves the same
  page on `http://localhost:8765/skylar` through the cable (photos and transcripts come across; recordings do not).

Found while testing through the cable: saving the profile cut it from 371 to 213 characters. The serial
receive buffer was the default 256 bytes and a long line arrives faster than the main loop reads it.
Three changes: the buffer is 4 KB (16 KB cost too much internal RAM: the start-up low went from 33 KB to
15 KB), the bridge sends a long line 256 bytes at a time with 30 ms between, and any text to be stored comes
with its byte length and is refused if it arrives a different size. Internal RAM free with the server running:
94 KB online and idle.
The browser's own lazy image loading did not fire in one test browser; thumbnails are fetched one at a time by the page.

Head control on the web page (6 Dec): up, down, left, right and centre on the Remote tab (`op=head`), refused
while talking, recording, dancing or asleep, when the servos are unpowered or busy. Testing it showed a turn
to Skylar's left from rest did nothing, by voice as well: the head settles 3 to 4 degrees right of centre, a
turn may not cross the centre "detent" unless it starts on it, and "on it" meant within 2 degrees, so every
left turn was clipped to the centre it was already at. The tolerance is now 6 degrees.

## Archive index, 6 Dec 2026

Opening the Archive page read the whole card every time: 4.4 s for about 300 items, with the display, touch
and the web remote frozen for the length of it. The agent's `get_status` did the same in the middle of a
conversation (its "stale after a minute" test compared the clock with how long the last read took, so it was
always true). The index is now read once after start-up in slices of at most 6 ms a main-loop pass (317 items:
7.5 s of work spread over 25 s, paused while audio is being captured or the camera is live) and kept from then
on: a new photo or recording is put in as it is made, a deleted one taken out, and nothing reads the card to
open the page. "re scan" and the web page's rescan start another background read; the old index stays in use
until the new one is whole. Stepping Camera, Archive, Memory, Archive a second apart now logs them a second
apart; the longest main-loop pass in that stretch was 0.36 s (the camera starting), where it was 4.4 s.
