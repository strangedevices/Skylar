// Skylar firmware entry point. See docs/spec.md.
#include <M5StackChan.h>
#include <SD.h>
#include "core/Log.h"
#include "core/Config.h"
#include "core/Gimbal.h"
#include "core/TopSensor.h"
#include "ui/Shell.h"
#include "screens/FaceScreen.h"
#include "screens/LogScreen.h"
#include "screens/StubScreen.h"

static Shell shell;
static FaceScreen faceScreen;
static LogScreen logScreen;
static StubScreen recorderScreen("Recorder", "audio + image grabs, soon");
static StubScreen cameraScreen("Camera", "live view, soon");
static StubScreen archiveScreen("Archive", "browse and search, soon");
static StubScreen transcribeScreen("Transcribe", "online only, soon");
static StubScreen settingsScreen("Settings", "wifi, volume, soon");
static bool sdOk = false;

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
