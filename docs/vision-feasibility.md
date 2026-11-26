# Local vision on Skylar: feasibility

Measured 24 Nov 2026 with `firmware/bench-vision` on the StackChan's CoreS3
(ESP32-S3, 8 MB quad PSRAM, GC0308 camera at QVGA RGB565). The question: can
on-device vision models realistically become part of Skylar, alongside
speech recognition, speech synthesis and, soon, network code?

**Short answer: yes for one narrow, valuable job, and no for the broad
"visual attention" pipeline in the research notes.** A face or person
detector run in short glances is affordable and would give Skylar something
it lacks: knowing whether someone is there, and where, beyond the 22 cm its
proximity sensor can see. Continuous multi-model watching, object labelling
and anything YOLO-sized are out of reach on this chip.

## What was tested

The Arduino core already bundles three ML runtimes (`versions.txt` in the
framework package): ESP-DL 3.3.11, ESP-NN 1.3.2 and TensorFlow Lite Micro
1.4.0. No extra library is needed. The bench uses ESP-DL with Espressif's
pre-trained ESP32-S3 models, fetched at the matching tag.

| Model | Input | Model file | Frame rate | Inference | Working RAM (PSRAM / internal) | Detects in a dim room at arm's length |
|---|---|---|---|---|---|---|
| Camera and preview only | | | 14-20 fps | | | |
| Face, two-stage (MSR + MNP) | 120x160 | 186 KB | 7.5-8.9 fps | 76-95 ms | 273 KB / 21 KB | yes when frontal: 0.7-1.1 per frame, scores to 1.0 |
| Pedestrian (Pico) | 224x224 | 425 KB | 2.9 fps | 313 ms | 577 KB / 32 KB | mostly: 0.2-0.9 per frame, score ~0.8 |
| Face (ESPDet Pico 224) | 224x224 | 469 KB | 2.4 fps | 381 ms | 389 KB / 40 KB | every frame, score 0.8, any angle tried |
| Hand (ESPDet Pico 224) | 224x224 | 485 KB | 2.6 fps | 353 ms | 387 KB / 38 KB | every frame with a hand up, score 0.88 |

Frame rates include a full-screen preview (37 ms a frame). Working RAM is
what the model allocates beyond its file; the bench also keeps a RAM copy of
each file, which a real integration would avoid by mapping it from flash.

Not benchmarked, on Espressif's own published ESP32-S3 timings: ImageNet
classification (MobileNetV2, 3.6 MB) at 0.9-1.3 s a frame, and COCO detection
(YOLO11n, 2.9 MB) at 6 s a frame at 320x320. They are too slow and too large
to consider.

## Costs that matter for Skylar

| Resource | Skylar today | Vision would add | Verdict |
|---|---|---|---|
| Flash (app) | 4.06 MB in a 5 MB slot | ESP-DL code ~1.9 MB, plus 0.2-0.5 MB per model | Does not fit the current slot. Fixable: the 16 MB flash has a 7 MB data partition Skylar does not use. Models can also live in their own partition |
| PSRAM | ~2.6 MB free | 0.6-0.9 MB: camera buffers 0.3 MB plus model working memory | Fits |
| Internal RAM | not yet measured in Skylar | 20-40 KB steady, with a dip of about 150 KB while a model loads | The real unknown. Wi-Fi and TLS also want internal RAM. Measure after the network stack is in |
| CPU | Recognition takes a whole core during a listening window; speech synthesis takes most of the other while speaking | 76 ms (face) to 380 ms a frame, using both cores | Cannot overlap listening or speaking. Must be scheduled into idle time |
| Camera | Brought up per still (280 ms), released after | Needs the sensor streaming while it looks | Fine in glances. Continuous streaming with SD writes loses frame lines |

## Why it is slower than the published figures

Inference here runs about 2.5 times slower than Espressif's numbers for the
same models (their face first stage: 33 ms; here: 76 ms). The prebuilt
Arduino core is compiled for size, with a 32 KB data cache and quad-SPI
PSRAM; Espressif's benchmarks use a performance build, a larger cache and
faster memory. Stopping the camera and the display during inference recovers
only about 10 percent. A custom-built core (optimised for speed, 64 KB data
cache) might close some of the gap. That is untested and is a significant
change to the build.

## Against the research notes

- "ESP-DL human detection at 15-25+ fps" and "an ambient watch loop at
  10-15 fps": not on this build. The best case is about 8 fps for the small
  face model with nothing else running.
- Proximity-gated full-frame versus tiled sampling: sound in principle, but
  with one model costing 76-380 ms, running a centre crop plus a rotating
  tile every cycle is a 1-4 fps loop. The simpler "run one detector on the
  whole frame when there is a reason to look" gets the same value.
- TensorFlow Lite Micro with FOMO or Visual Wake Words: the runtime is
  bundled and should work, and a FOMO face model would be smaller and likely
  faster. It needs an exported model (an Edge Impulse project or the TFLM
  person-detection example data) and was not tested. Worth a follow-up only
  if the ESP-DL face model proves too slow in use.
- 1000-class or 80-class labelling on device: no. That is what the cloud
  tier is for, and the notes' escalation idea (send a JPEG when something
  interesting is seen) fits Skylar's fall-forward design well. A still is
  already 12-15 KB.

## Recommendation

Treat local vision as an occasional **glance**, not a stream:

1. **When to look**: on attention, at the end of a look-around glance, and
   perhaps every so often when idle on the Face screen. Never during a
   listening window, speech, recording or an interview.
2. **What to run**: the two-stage face detector (186 KB, ~80 ms). A second
   or two of frames answers "is someone facing me, and where".
3. **What it buys**:
   - turn the head to face the person on attention, instead of to centre;
   - set the resting pitch from where faces actually are, the "more
     sophisticated vision-based method" the gimbal notes anticipate;
   - notice someone looking at Skylar from across a desk, beyond proximity
     range;
   - frame photos and interview shots on the face.
4. **Optional second model**: the pedestrian detector (3 fps) for "a person
   is in the room" at distances where a face is too small. Hand detection
   works but at 2.6 fps it is presence, not gesture.
5. **Order of work**: bring up Wi-Fi and the network stack first, measure
   the internal RAM that is left, then decide. If under about 200 KB of
   internal RAM is free with a connection open, vision should load its model
   only while the network is idle, or stay out.

Estimated integration cost if it goes ahead: a repartition (app slot to
7 MB), a `Vision` module that owns the camera for a glance and reports a
face box, and personality hooks. Perhaps two sessions of work.

## Intended use (decided 24 Nov 2026)

Basic face triggering and tracking, plus simple events such as a raised
hand, while the head is in looking-around mode, combined with the ambient
light and proximity sensors: light to skip looking when the room is too dark
for the camera, proximity to hand over to the close-range reactions that
already exist. To be built after Wi-Fi, once the internal RAM left over is
known.

## Update after Wi-Fi (25 Nov 2026)

With the radio up Skylar has about 90 KB of internal RAM free (211 KB before
it starts). The vision models dip about 150 KB of internal RAM while loading,
so a model cannot be loaded while the network is connected. Options when
this is built: load the face model once at boot before the radio starts and
keep it loaded (20-40 KB steady), or drop the radio for the glance. Loading
at boot is the obvious first thing to try. The enlarged 10 MB app slot now
has room for ESP-DL's 1.9 MB.

## Update after the RAM work (26 Nov 2026)

Internal RAM is no longer the obstacle it was: about 106 KB is free online
and idle, and about 90 KB during a conversation (see hardware.md,
"Internal RAM"). The largest single free block is about 31 KB, so the
model's ~150 KB loading dip still needs checking in the real firmware; it
may be many small allocations (fine) or a few large ones (not).

## Reproducing

```
cd firmware/bench-vision
pwsh ./get_models.ps1        # fetches the five model files from esp-dl v3.3.11
pio run -t upload
```

Serial keys: `0`-`4` choose a mode, `a` runs every mode for 8 s and prints a
summary, `d` toggles the preview, `e` flips the RGB565 byte order (the camera
is big-endian), `g` switches the camera to single-buffer mode, `t` lowers
the first-stage score threshold, `s` prints status. Flashing this bench
replaces the Skylar firmware; flash `firmware/skylar` again afterwards. The
speech model partition is not touched.
