// Skylar firmware entry point. See docs/spec.md.
#include <M5StackChan.h>
#include <SD.h>
#include <functional>
#include "core/Log.h"
#include "core/Config.h"
#include "core/Gimbal.h"
#include "core/TopSensor.h"
#include "ui/Shell.h"
#include "screens/FaceScreen.h"
#include "screens/LogScreen.h"
#include "screens/StubScreen.h"
#include "screens/RecorderScreen.h"
#include "core/Recorder.h"
#include "core/Camera.h"

static Shell shell;
static FaceScreen faceScreen;
static LogScreen logScreen;
static RecorderScreen recorderScreen;
static StubScreen cameraScreen("Camera", "live view, soon");
static StubScreen archiveScreen("Archive", "browse and search, soon");
static StubScreen transcribeScreen("Transcribe", "online only, soon");
static StubScreen settingsScreen("Settings", "wifi, volume, soon");
static bool sdOk = false;

static void dumpBase64(const char* path) {
  File f = SD.open(path, FILE_READ);
  if (!f) { Serial.printf("no file %s\n", path); return; }
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  Serial.printf("--- b64 %s %lu ---\n", path, (unsigned long)f.size());
  uint8_t b[3]; int n; char out[5] = {0}; int col = 0;
  while ((n = f.read(b, 3)) > 0) {
    uint32_t v = (b[0] << 16) | ((n > 1 ? b[1] : 0) << 8) | (n > 2 ? b[2] : 0);
    out[0] = tbl[(v >> 18) & 63]; out[1] = tbl[(v >> 12) & 63];
    out[2] = n > 1 ? tbl[(v >> 6) & 63] : '='; out[3] = n > 2 ? tbl[v & 63] : '=';
    Serial.print(out); if (++col == 76) { Serial.print('\n'); col = 0; }
  }
  Serial.println("\n--- end b64 ---"); f.close();
}

static void mountSd() {
  SPI.begin(GPIO_NUM_36, GPIO_NUM_35, GPIO_NUM_37, GPIO_NUM_4);
  sdOk = SD.begin(GPIO_NUM_4, SPI, 25000000);
  if (sdOk) {
    SD.mkdir("/skylar"); SD.mkdir("/skylar/log");
    Log::setSdReady(true);
  }
  LOGF("sd: %s", sdOk ? "mounted" : "missing");
}

void setup() {
  M5StackChan.begin();
  Serial.begin(115200);
  Log::begin();
  delay(200);
  LOGF("skylar boot, build %s %s", __DATE__, __TIME__);
  auto& d = M5StackChan.Display();
  d.setRotation(0);
  mountSd();
  if (sdOk) {
    if (config.load()) LOGF("config: loaded, %d wifi, voice %s", (int)config.wifi.size(), config.voiceProvider.c_str());
    else LOGF("config: %s (defaults)", config.error.c_str());
  }
  d.setBrightness(config.brightness);
  M5.Speaker.setVolume(config.volume);
  Gimbal::begin(config.pitchHome);
  Recorder::begin();
  LOGF("mic: magnification %d, spk rate %lu", (int)M5.Mic.config().magnification, (unsigned long)M5.Speaker.config().sample_rate);
  Camera::begin();
  TopSensor::begin();

  shell.addScreen(&faceScreen);
  shell.addScreen(&recorderScreen);
  shell.addScreen(&cameraScreen);
  shell.addScreen(&archiveScreen);
  shell.addScreen(&transcribeScreen);
  shell.addScreen(&settingsScreen);
  shell.addScreen(&logScreen);
  shell.setTier(Tier::Local);
  shell.begin(d);
  M5.Speaker.tone(660, 80); delay(100); M5.Speaker.tone(880, 120);
  LOGF("ready: psram %u KB free, bat %d%%", (unsigned)(ESP.getFreePsram() / 1024), M5.Power.getBatteryLevel());
}

void loop() {
  M5StackChan.update();          // also runs M5.update() for touch and power
  uint32_t now = millis();

  // Top touch sensor: click = attention, swipes nudge pitch (direction mapping to be confirmed).
  switch (TopSensor::update(now)) {
    case TopSensor::Event::Click: faceScreen.attention(); shell.goTo(0); break;
    case TopSensor::Event::SwipeForward: Gimbal::nudgePitch(+10); break;
    case TopSensor::Event::SwipeBackward: Gimbal::nudgePitch(-10); break;
    case TopSensor::Event::Hold: Gimbal::nudgePitch(-10); break;   // reliable fallback for look down
    default: break;
  }
  Recorder::update(now);
  Camera::update(now);
  faceScreen.setSpeaking(Recorder::state() == Recorder::State::Playing ? Recorder::level() : 0);
  shell.update(now);

  static uint32_t lastTick = 0;
  if (now - lastTick >= 30000) {
    lastTick = now;
    LOGF("tick: bat %d%% yaw %d pitch %d", M5.Power.getBatteryLevel(), Gimbal::yaw(), Gimbal::pitch());
  }

  // Serial test hooks: w = working border on/off, o/t/l = tier colours, a = attention
  while (Serial.available()) {
    char ch = (char)Serial.read();
    static bool working = false;
    if (ch == 'w') { working = !working; shell.setWorking(working); LOGF("border working %d", (int)working); }
    else if (ch == 'o') shell.setTier(Tier::Online);
    else if (ch == 't') shell.setTier(Tier::Tethered);
    else if (ch == 'l') shell.setTier(Tier::Local);
    else if (ch == 'a') { faceScreen.attention(); shell.goTo(0); }
    else if (ch == 'n') shell.next();
    else if (ch == 'p') shell.prev();
    else if (ch == 'h') Gimbal::home();
    else if (ch == 'H') { static bool hb = false; hb = !hb; faceScreen.holdHalfBlink(hb); LOGF("half blink hold %d", (int)hb); }
    else if (ch == 'u') Gimbal::nudgePitch(+10);
    else if (ch == 'd') Gimbal::nudgePitch(-10);
    else if (ch == 'Q') { static bool slp = false; slp = !slp; M5StackChan.TouchSensor.setSleep(slp); LOGF("top sensor sleep %d", (int)slp); }
    else if (ch == 'V') { static bool sp = true; sp = !sp; M5StackChan.setServoPowerEnabled(sp); LOGF("servo power %d", (int)sp); }
    else if (ch == 'E') { static bool dsleep = false; dsleep = !dsleep; if (dsleep) M5StackChan.Display().sleep(); else M5StackChan.Display().wakeup(); LOGF("display sleep %d", (int)dsleep); }
    else if (ch == 'N') { static bool ro = false; ro = !ro; Recorder::setRamOnly(ro); }
    else if (ch == 'y') { static bool sync = true; sync = !sync; M5StackChan.Motion.setAutoAngleSyncEnabled(sync); LOGF("auto angle sync %d", (int)sync); }
    else if (ch == 'R') { if (Recorder::state() == Recorder::State::Recording) Recorder::stopRecording(); else Recorder::startRecording(); }
    else if (ch == 'P') { if (Recorder::state() == Recorder::State::Playing) Recorder::stopPlayback(); else Recorder::playLast(); }
    else if (ch == 'g') Recorder::grabNow();
    else if (ch == 'J') {                         // dump newest /skylar/images jpg as base64
      File d = SD.open("/skylar/images"); String newest;
      for (File f = d.openNextFile(); f; f = d.openNextFile()) if (!f.isDirectory()) newest = String("/skylar/images/") + f.name();
      d.close(); dumpBase64(newest.c_str());
    }
    else if (ch == 'W') dumpBase64(Recorder::lastWav());
    else if (ch == 'b') { if (Recorder::state() == Recorder::State::Recording) LOGF("tone refused while recording"); else { M5.Speaker.tone(440, 2000); LOGF("tone 440 Hz 2 s"); } }    else if (ch == 'G') { int g = Recorder::grabInterval(); Recorder::setGrabInterval(g ? 0 : 5); }
    else if (ch == 'D') {
      std::function<void(const char*, int)> ls = [&](const char* dir, int depth) {
        File d = SD.open(dir); if (!d) return;
        for (File f = d.openNextFile(); f; f = d.openNextFile()) {
          Serial.printf("%*s%s%s %lu\n", depth * 2, "", f.name(), f.isDirectory() ? "/" : "", (unsigned long)f.size());
          if (f.isDirectory() && depth < 4) { char sub[128]; snprintf(sub, sizeof sub, "%s/%s", dir, f.name()); ls(sub, depth + 1); }
        }
        d.close();
      };
      Serial.println("--- /skylar ---"); ls("/skylar", 0); Serial.println("--- end ---");
    }
    else if (ch == 'm') { static bool fast = false; fast = !fast; TopSensor::setFastMode(fast); }
    else if (ch == 'r') { Serial.println("--- log dump ---"); for (int i = 0; i < Log::count(); ++i) Serial.println(Log::line(i)); Serial.println("--- end ---"); }
    else if (ch == 'z') { static bool rel = true; rel = !rel; M5StackChan.Motion.setAutoTorqueReleaseEnabled(rel); LOGF("auto torque release %d", (int)rel); }
    else if (ch == 'k') { M5StackChan.TouchSensor.recalibrate(); LOGF("top sensor recalibrated"); }
    else if (ch >= '0' && ch <= '7') { M5StackChan.TouchSensor.setSensitivity(SI12T_Type_Low, (SI12T_Sensitivity_Level)(ch - '0')); LOGF("top sensor sensitivity low/%c", ch); }
    else if (ch == 'T') M5StackChan.Motion.setTorqueEnabled(true);
    else if (ch == 'F') { static bool fr = true; fr = !fr; shell.setFramesEnabled(fr); LOGF("frames %d", (int)fr); }
    else if (ch == 'L') { static bool sl = true; sl = !sl; Log::setSdReady(sl && sdOk); LOGF("sd log %d", (int)sl); }
    else if (ch == 'B') { static int b = 128; b = b == 128 ? 255 : (b == 255 ? 64 : 128); M5StackChan.Display().setBrightness(b); LOGF("brightness %d", b); }
    else if (ch == 'S') { M5.Speaker.end(); LOGF("speaker end"); }
    else if (ch == '[' || ch == ']' || ch == '}') { int b = ch == '[' ? 64 : (ch == ']' ? 128 : 255); M5StackChan.Display().setBrightness(b); LOGF("brightness %d", b); }
  }
  delay(5);
}
