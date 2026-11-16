# Skylar hardware: M5Stack StackChan (SKU K151)

Verified on the bench 16 Nov 2026 with the `firmware/hello` bring-up sketch.
Device on this machine: COM4 (ESP32-S3 native USB, VID 303A PID 1001).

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
  (servos, LEDs, touch zones, IR, NFC, battery). Not yet tried.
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
- Full duplex: M5.Mic.record() works while M5.Speaker plays (16 kHz mono).
  Mic picks up the speaker at RMS ~21800. Sketch: `firmware/bench-audio`.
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
