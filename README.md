# Skylar

An audio and imaging personal companion ("Oni") built on the M5Stack StackChan
with custom firmware. Fall-forward design: always useful standalone, and uses
Wi-Fi or a USB tether to reach extra AI capability when it is available.

- `docs/spec.md` - the working specification (draft 2) with settled decisions
  and bench results.
- `docs/hardware.md` - what the StackChan hardware is and how it is wired.
- `firmware/hello` - bring-up sketch: display, speaker, SD, I2C scan of the body.
- `firmware/bench-yaw` - servo yaw feedback probe (serial driven).
- `firmware/bench-audio` - mic and speaker full-duplex check.
- `firmware/bench-tts` - SVOX Pico text-to-speech timing.
- `firmware/lib/picotts` - PlatformIO wrapper for the esp-picotts engine.
- `firmware/third_party/esp-picotts` - git submodule (DiUS, Apache 2.0).

Clone with `git clone --recurse-submodules`. Build any firmware folder with
`pio run`, flash with `pio run -t upload` (port COM4 in the ini files).
