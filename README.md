# Skylar

An audio and imaging personal companion ("Oni") built on the M5Stack StackChan
with custom firmware. Fall-forward design: always useful standalone, and it
will use Wi-Fi or a USB tether to reach extra AI capability when available.

Local mode is complete: a face with a personality, voice commands, local
speech, a recorder, a guided stereo interview, camera, archive, dance, and
behaviours driven by touch, proximity and movement. Cloud features come next.

## Layout

- `docs/spec.md` - what Skylar does and what comes next.
- `docs/hardware.md` - the hardware, pin maps, and measured findings behind
  the engineering choices. Read it before touching audio, listening or motion.
- `docs/vision-feasibility.md` - can local vision models be part of Skylar? Measurements and a recommendation.
- `docs/skylar.example.json` - template for `/skylar.json` on the SD card.
- `firmware/skylar` - the firmware.
- `firmware/lib/picotts` - PlatformIO wrapper for the SVOX Pico engine.
- `firmware/third_party/esp-picotts` - git submodule (DiUS, Apache 2.0).
- `firmware/hello`, `firmware/bench-*` - bring-up and bench sketches kept as
  reproductions of the findings in the hardware notes:

  | Sketch | What it shows |
  |---|---|
  | hello | display, speaker, SD, I2C scan of head and body |
  | bench-yaw | servo yaw feedback and its dead zone |
  | bench-audio | microphone corrupted while the speaker runs |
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

The upload port is set to COM4 in the `platformio.ini` files. An SD card is
expected; Skylar creates its `/skylar` folders on first use.

## Licences

Firmware in this repository is the author's own. `src/core/sr/sky_sr.c` is a
modified copy of arduino-esp32's ESP_SR layer (LGPL-2.1). The Pico engine
comes from esp-picotts (Apache 2.0) with its SVOX language data.
