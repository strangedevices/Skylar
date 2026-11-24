// Skylar firmware entry point. See docs/spec.md.
#include <M5StackChan.h>
#include "core/Clock.h"
#include <SD.h>
#include <functional>
#include <initializer_list>
#include <iterator>
#include "core/Log.h"
#include "core/Config.h"
#include "core/Gimbal.h"
#include "core/TopSensor.h"
#include "ui/Shell.h"
#include "screens/FaceScreen.h"
#include "screens/LogScreen.h"
#include "screens/StubScreen.h"
#include "screens/RecorderScreen.h"
#include "screens/CameraScreen.h"
#include "screens/ArchiveScreen.h"
#include "screens/HelpScreen.h"
#include "screens/InterviewScreen.h"
#include "screens/SettingsScreen.h"
#include "screens/DanceScreen.h"
#include "core/Settings.h"
#include "core/Interview.h"
#include "core/MoveSense.h"
#include "core/Recorder.h"
#include "core/Camera.h"
#include "core/Speech.h"
#include "core/Listen.h"
#include "core/Proximity.h"
#include "core/Personality.h"
#include "core/Leds.h"
#include "core/Dance.h"
#include "core/sr/sky_sr.h"

static Shell shell;
static FaceScreen faceScreen;
static LogScreen logScreen;
static RecorderScreen recorderScreen;
static CameraScreen cameraScreen;
static ArchiveScreen archiveScreen;
static StubScreen transcribeScreen("Network", "wifi, API keys, transcribe: soon");
static SettingsScreen settingsScreen;
static DanceScreen danceScreen;
static HelpScreen helpScreen;
static InterviewScreen interviewScreen;
static bool sdOk = false;
static uint32_t listenUntil = 0;
static uint32_t listenPendingAt = 0;

static void openListening() {
  if (Recorder::state() != Recorder::State::Idle || Speech::isSpeaking()) return;
  if (Listen::start()) { listenUntil = millis() + 10000; faceScreen.setExpression(Expression::Curious, 8000); }
}

static void sayAny(std::initializer_list<const char*> opts);

static void speakTime() {
  auto dt = Clock::now();
  char s[64];
  if (dt.date.year < 2024) strcpy(s, "I do not know the time yet. Set my clock on the settings page.");
  else {
    int h = dt.time.hours % 12; if (h == 0) h = 12;
    snprintf(s, sizeof s, "It is %d %02d %s.", h, dt.time.minutes, dt.time.hours < 12 ? "A M" : "P M");
  }
  Speech::say(s);
}

// Every attention source comes through here. A dance in progress is stopped by
// attention once it has run its minimum time; before that, attention is ignored.
static void raiseAttention(const char* source) {
  if (Personality::asleep()) { LOGF("attention (%s) woke Skylar", source); Personality::wake(); return; }
  // A tap during an interview's set-up moves aborts it.
  if (Interview::sensesSuspended()) return;      // interview countdown: only the on-screen stop button cancels
  // While recording the mic is busy, so a tap on the head or a hand close in stops it.
  if (Recorder::state() == Recorder::State::Recording) {
    if (Recorder::elapsedMs() < 2000) { LOGF("attention (%s) ignored: recording just started", source); return; }
    LOGF("attention (%s) stopped the recording", source);
    Recorder::stopRecording(); Personality::noteActivity(); sayAny({"All done.", "Got all that.", "Okay, stopped."});
    return;
  }
  Personality::noteActivity();
  if (Dance::active()) {
    if (!Dance::requestStop()) return;
    LOGF("attention (%s) ended the dance", source);
    faceScreen.attention(); shell.goTo(0);
    listenPendingAt = millis() + 1000;      // let the head get home before servo power drops for listening
    return;
  }
  LOGF("attention: %s", source);
  if (Speech::isSpeaking()) Speech::stop();
  faceScreen.attention(); shell.goTo(0); openListening();
}

// Pick one of a few lines so replies do not sound canned.
static void sayAny(std::initializer_list<const char*> opts) {
  auto it = opts.begin(); std::advance(it, esp_random() % opts.size());
  Speech::say(*it);
}

static void handleCommand(int cmd) {
  LOGF("command: %s (phrase %d)", Listen::cmdName(cmd), Listen::lastPhraseId());
  faceScreen.setExpression(Expression::Happy, 1200);
  switch (cmd) {
    case Listen::CMD_RECORD: shell.goToScreen(&recorderScreen); Recorder::startRecording(); break;   // no spoken reply: the mic takes the audio path at once
    case Listen::CMD_STOP: Speech::stop(); break;
    case Listen::CMD_PHOTO: Recorder::grabNow(); sayAny({"Got it!", "Click. Lovely.", "Ooh, nice one.", "That is a keeper."}); break;
    case Listen::CMD_LOOK_AT_ME: Gimbal::home(); faceScreen.lookAt(0, 0); break;
    case Listen::CMD_LOOK_AROUND: shell.goTo(0); Personality::requestLook(); break;
    case Listen::CMD_TIME: speakTime(); break;
    case Listen::CMD_SLEEP: shell.goTo(0); Personality::sleep(); break;
    case Listen::CMD_LOUDER: Settings::setVolume(Settings::volume() + 40); sayAny({"Is this better?", "Louder it is.", "Can you hear me now?"}); break;
    case Listen::CMD_QUIETER: Settings::setVolume(std::max(90, Settings::volume() - 40)); sayAny({"Okay, softer.", "Inside voice.", "Shh. Like this?"}); break;
    case Listen::CMD_FACE: shell.goTo(0); break;
    case Listen::CMD_LOG: shell.goToScreen(&logScreen); break;
    case Listen::CMD_DANCE: shell.goTo(0); Dance::start(); break;
    case Listen::CMD_MUTE: faceScreen.setMuted(true); break;
    case Listen::CMD_UNMUTE: faceScreen.setMuted(false); Speech::setMuted(false); sayAny({"Phew. I can talk again.", "Oh good, I missed talking.", "I am back."}); break;
    case Listen::CMD_PLAY: shell.goToScreen(&recorderScreen); if (!Recorder::playLast()) sayAny({"I have nothing to play yet.", "Nothing recorded yet."}); break;
    case Listen::CMD_SHOW_PHOTO: archiveScreen.showNewestImage(); shell.goToScreen(&archiveScreen); archiveScreen.showNewestImage(); break;
    case Listen::CMD_OPEN_CAMERA: shell.goToScreen(&cameraScreen); break;
    case Listen::CMD_OPEN_RECORDER: shell.goToScreen(&recorderScreen); break;
    case Listen::CMD_OPEN_ARCHIVE: shell.goToScreen(&archiveScreen); break;
    case Listen::CMD_OPEN_SETTINGS: shell.goToScreen(&settingsScreen); break;
    case Listen::CMD_HELP: shell.goToScreen(&helpScreen); sayAny({"Here is what I can do.", "Have a read of this."}); break;
    case Listen::CMD_HEAD_UP: Gimbal::nudgePitch(+8); break;
    case Listen::CMD_HEAD_DOWN: Gimbal::nudgePitch(-8); break;
    case Listen::CMD_HEAD_LEFT: Gimbal::turnYawBy(+15); break;      // Skylar's own left
    case Listen::CMD_HEAD_RIGHT: Gimbal::turnYawBy(-15); break;
    case Listen::CMD_OPEN_DANCE: shell.goToScreen(&danceScreen); break;
    case Listen::CMD_INTERVIEW: shell.goToScreen(&interviewScreen); if (!Interview::start()) LOGF("interview: cannot start now"); break;
    case Listen::CMD_HELLO: {
      static const char* kHello[] = {"Hello you.", "Hi there!", "Hey, hey.", "Oh, hello again.", "Hi! Good to see you.", "Well hello.", "Hello there, friend.", "Hey! What are we doing?"};
      static int last = -1; int pick;
      do { pick = esp_random() % 8; } while (pick == last);
      last = pick; Speech::say(kHello[pick]); break;
    }
    default: break;
  }
}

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
  // The UI loop must win over the ESP-SR feed/detect tasks (priority 5): it is
  // light (touch polling, a face frame every 66-125 ms) and they take the rest.
  vTaskPrioritySet(nullptr, 6);
  Serial.begin(115200);
  // Native USB CDC: with a PC attached but no terminal reading, every write
  // blocks until its timeout (default 100 ms). A tap logs several lines, so
  // the UI felt a second late whenever the USB cable went to a computer.
  Serial.setTxTimeoutMs(0);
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
  Settings::begin();                    // volume, mic gain and dance settings from flash
  Gimbal::begin(config.pitchHome);
  Recorder::begin();
  LOGF("mic: magnification %d, spk rate %lu", (int)M5.Mic.config().magnification, (unsigned long)M5.Speaker.config().sample_rate);
  Camera::begin();
  Speech::begin();
  Proximity::begin();
  Personality::begin(&faceScreen);
  Leds::begin();
  MoveSense::begin();
  Dance::begin(&faceScreen);
  Listen::begin();
  TopSensor::begin();

  shell.addScreen(&faceScreen);
  shell.addScreen(&recorderScreen);
  shell.addScreen(&interviewScreen);
  shell.addScreen(&danceScreen);
  shell.addScreen(&cameraScreen);
  shell.addScreen(&archiveScreen);
  shell.addScreen(&transcribeScreen);
  shell.addScreen(&settingsScreen);
  shell.addScreen(&helpScreen);
  shell.addScreen(&logScreen);
  shell.setTier(Tier::Local);
  shell.begin(d);
  M5.Speaker.tone(660, 80); delay(100); M5.Speaker.tone(880, 120);
  LOGF("ready: psram %u KB free, bat %d%%", (unsigned)(ESP.getFreePsram() / 1024), M5.Power.getBatteryLevel());
  Personality::event(Personality::Event::Boot);
}

// Loop profiler: max and total microseconds per section, reported every 5 s.
struct Prof { const char* name; uint32_t maxUs, totUs; };
static Prof prof[] = { {"bsp.update", 0, 0}, {"topsensor", 0, 0}, {"recorder", 0, 0}, {"camera", 0, 0}, {"shell", 0, 0}, {"serial", 0, 0}, {"loop", 0, 0} };
static uint32_t profLoops = 0, profLast = 0;
static inline void profAdd(int i, uint32_t t0) { uint32_t d = micros() - t0; prof[i].totUs += d; if (d > prof[i].maxUs) prof[i].maxUs = d; }

void loop() {
  uint32_t tLoop = micros();
  uint32_t t0 = micros();
  M5StackChan.update();          // also runs M5.update() for touch and power
  profAdd(0, t0);
  uint32_t now = millis();

  // Top touch sensor: click = attention, swipes nudge pitch (direction mapping to be confirmed).
  t0 = micros();
  t0 = micros();
  auto topEv = TopSensor::update(now);
  if (Interview::sensesSuspended()) topEv = TopSensor::Event::None;   // senses are suspended for the interview countdown and pose
  if (topEv != TopSensor::Event::None) Personality::noteActivity();
  switch (topEv) {
    case TopSensor::Event::Click: raiseAttention("top tap"); break;
    case TopSensor::Event::SwipeForward: if (!Dance::active()) Gimbal::nudgePitch(+10); break;
    case TopSensor::Event::SwipeBackward: if (!Dance::active()) Gimbal::nudgePitch(-10); break;
    case TopSensor::Event::Hold: if (!Dance::active()) Gimbal::nudgePitch(-10); break;   // reliable fallback for look down
    default: break;
  }
  profAdd(1, t0);
  // Proximity attention: a hand within ~4 cm of the front, but only on the Face
  // screen and not when the LCD is being touched (reaching for a button or the
  // face itself is already handled by touch).
  Proximity::update(now);
  const bool numb = Personality::asleep() || Interview::sensesSuspended();
  faceScreen.setInterest(numb ? 0 : Proximity::level());
  Leds::setLevel(numb ? 0 : Proximity::level());
  Leds::update(now);
  Dance::update(now);
  Interview::update(now);
  Settings::update(now);
  if (danceScreen.takeStart()) { shell.goTo(0); Dance::start(); }
  { auto ps = Personality::state();
    Gimbal::update(now, (ps == Personality::State::Idle || ps == Personality::State::Attentive) && !Dance::active() && !Interview::active()); }
  // Being moved or turned by someone.
  if (Dance::active()) MoveSense::suppress(1000);
  MoveSense::update(now);
  { float deg; auto mv = MoveSense::poll(deg);
    if (mv == MoveSense::Event::Moved) Personality::moved();
    else if (mv == MoveSense::Event::Turned) Personality::turned(deg); }
  Speech::setMuted(faceScreen.muted());
  if (listenPendingAt && (int32_t)(millis() - listenPendingAt) >= 0) { listenPendingAt = 0; if (!Dance::active()) openListening(); }
  if (faceScreen.takeCentreTap()) raiseAttention("face tap");
  {
    static uint32_t lastLcdTouch = 0;
    if (M5.Touch.getCount() > 0) lastLcdTouch = now;
    if (Proximity::approached()) {
      bool onFace = shell.current() == &faceScreen;
      bool touching = now - lastLcdTouch < 700;
      bool recording = Recorder::state() == Recorder::State::Recording;
      LOGF("prox: approach (count %d)%s", Proximity::raw(), recording ? ", recording" : (!onFace ? ", ignored: not on Face" : (touching ? ", ignored: screen touch" : "")));
      if (recording) raiseAttention("approach"); else if (onFace && !touching) { Leds::flash(120, 120, 120, 250); raiseAttention("approach"); }
    }
  }
  t0 = micros(); Recorder::update(now); profAdd(2, t0);
  t0 = micros(); Camera::update(now); Log::update(now); profAdd(3, t0);
  t0 = micros(); Speech::update(now); profAdd(3, t0);
  {
    Listen::update(now);
    static bool armed = false;
    if (Listen::cueDue()) { armed = true; faceScreen.setExpression(Expression::Alert, 600); LOGF("listen: speak now"); }
    if (!Listen::isListening()) armed = false;
    faceScreen.setListening(Listen::isListening() ? (armed ? 2 : 1) : 0, Listen::level() * 8.0f);
    int cmd; auto ev = Listen::poll(cmd);
    if (ev == Listen::Event::Command) { Listen::stop(); handleCommand(cmd); }
    else if (ev == Listen::Event::Timeout) { Listen::stop(); LOGF("listen: timeout"); Personality::event(Personality::Event::NoCommand); }
    if (Listen::isListening() && now > listenUntil) {
      static uint32_t drainUntil = 0;
      if (now <= listenUntil + 1) drainUntil = now + 6000;
      Listen::closeMic();
      if (Listen::isDrained() || now > drainUntil) { Listen::stop(); LOGF("listen: window expired"); Personality::event(Personality::Event::NoCommand); }
    }
  }
  faceScreen.setSpeaking(Speech::isSpeaking() ? Speech::level() : (Recorder::state() == Recorder::State::Playing ? Recorder::level() : 0));
  // While listening, recognition needs nearly all of core 1: the UI loop steps
  // back (priority below the SR tasks, slow frames, longer sleeps) for the window.
  {
    static bool stepped = false;
    bool lst = Listen::isListening();
    if (lst != stepped) { stepped = lst; vTaskPrioritySet(nullptr, lst ? 4 : 6); }
    shell.setFrameInterval(lst ? 250 : 66);
  }
  // Personality: anything the user does counts as activity; services holding
  // the audio path or the camera count as busy.
  if (M5.Touch.getCount() > 0) { if (Personality::asleep()) raiseAttention("touch"); else Personality::noteActivity(); }
  Personality::update(now, shell.current() == &faceScreen,
                      Listen::isListening() || Recorder::state() != Recorder::State::Idle || Camera::isLive() || Interview::active(), Dance::active());
  t0 = micros(); shell.update(now); profAdd(4, t0);

  static uint32_t lastTick = 0;
  if (now - lastTick >= 30000) {
    lastTick = now;
    LOGF("tick: %s bat %d%% usb %d (vbus %d mV, chg %d, ina %.0f mA) yaw %d pitch %d prox %d light %d", Personality::stateName(), M5.Power.getBatteryLevel(), (int)Personality::onUsbPower(), (int)M5.Power.getVBUSVoltage(), (int)M5.Power.isCharging(), M5StackChan.getBatteryCurrent() * 1000, Gimbal::yaw(), Gimbal::pitch(), Proximity::raw(), Proximity::ambient());
  }

  // Serial test hooks: w = working border on/off, o/t/l = tier colours, a = attention
  t0 = micros();
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch != 'r' && ch != 'O' && ch != 'j' && ch != 'q') Personality::noteActivity();   // read-only commands do not count
    static bool working = false;
    if (ch == 'w') { working = !working; shell.setWorking(working); LOGF("border working %d", (int)working); }
    else if (ch == 'o') shell.setTier(Tier::Online);
    else if (ch == 't') shell.setTier(Tier::Tethered);
    else if (ch == 'l') shell.setTier(Tier::Local);
    else if (ch == 'a') raiseAttention("serial");
    else if (ch == '!') Dance::start();
    else if (ch == '@' || ch == '#' || ch == '%') {   // rotation probe: '@' stop with rotateYaw(0), '#' with Motion.stop(), '%' both
      MoveSense::resetTurn(); MoveSense::suppress(6000);
      M5StackChan.Motion.rotateYaw(300);
      uint32_t t0 = millis(); bool stopped = false;
      while (millis() - t0 < 3000) {
        M5StackChan.update(); MoveSense::update(millis());
        uint32_t t = millis() - t0;
        if (!stopped && t >= 1000) { stopped = true; if (ch != '#') M5StackChan.Motion.rotateYaw(0); if (ch != '@') M5StackChan.Motion.stop(); Serial.printf("probe: stop issued at %lu ms, turned %.0f\n", (unsigned long)t, MoveSense::turned()); }
        static uint32_t lastP = 0; if (millis() - lastP >= 200) { lastP = millis(); Serial.printf("probe: %4lu ms turned %6.1f rate %6.1f servo %d moving %d\n", (unsigned long)t, MoveSense::turned(), MoveSense::yawRate(), Gimbal::yaw(), (int)Gimbal::moving()); }
        delay(5);
      }
      Gimbal::home();
    }
    else if (ch == 'U') faceScreen.toggleMute();
    else if (ch == 'H' && Serial.peek() == ':') { Serial.read(); String v = Serial.readStringUntil('\n'); handleCommand(v.toInt()); }   // inject a command id
    else if (ch == 'n') shell.next();
    else if (ch == 'p') shell.prev();
    else if (ch == 'h') Gimbal::home();
    else if (ch == 'j') Personality::lookNow();
    else if (ch == 'A' && Serial.peek() == ':') { Serial.read(); String v = Serial.readStringUntil('\n'); Proximity::setAttentionCount(v.toInt()); }
    else if (ch == 'N' && Serial.peek() == ':') { Serial.read(); String v = Serial.readStringUntil('\n'); Proximity::setNoticeCount(v.toInt()); }
    else if (ch == 'O') LOGF("prox: count %d smooth %d baseline %d level %.2f (%.1f cm) attention at +%d, light %d", Proximity::raw(), Proximity::smoothed(), Proximity::base(), Proximity::level(), Proximity::cm(), Proximity::attentionAt(), Proximity::ambient());
    else if (ch == 'K') openListening();
    else if (ch == 'V') { SD.remove("/skylar/replay.wav"); bool ok = SD.rename("/skylar/listen-debug.wav", "/skylar/replay.wav"); LOGF("kept debug wav as replay.wav: %d", (int)ok); }
    else if (ch == 'v') { static bool rp = false; rp = !rp; Listen::setReplay(rp ? "/skylar/replay.wav" : "", 1000); }
    else if (ch >= '5' && ch <= '8') { int k = ch - '5'; Listen::setExperiment(k & 1, k & 2); }
    else if (ch == '9') { static bool np = false; np = !np; Listen::setNoPause(np); }
    else if (ch == 'C') {                          // C:<id>:<phrase>  |  C:clear  |  C:apply  |  C:defaults
      String line = Serial.readStringUntil('\n'); line.trim();
      if (line.startsWith(":")) line = line.substring(1);
      if (line == "clear") Listen::clearScratch();
      else if (line == "apply") Listen::applyCommands(false);
      else if (line == "defaults") Listen::applyCommands(true);
      else { int sep = line.indexOf(':'); if (sep > 0) Listen::addScratch(line.substring(0, sep).toInt(), line.substring(sep + 1).c_str()); }
    }
    else if (ch == 'R' && Serial.peek() == ':') {   // R:<path>  replay that file on the next window; R: alone = mic
      Serial.read(); String path = Serial.readStringUntil('\n'); path.trim();
      Listen::setReplay(path.c_str(), 1000);
    }
    else if (ch == 'X' && Serial.peek() == ':') { Serial.read(); String path = Serial.readStringUntil('\n'); path.trim(); dumpBase64(path.c_str()); }
    else if (ch == 'T' && Serial.peek() == ':') { Serial.read(); String v = Serial.readStringUntil('\n'); sky_sr_set_threshold(v.toFloat()); }
    else if (ch == 'I') sky_sr_info();
    else if (ch == 'Z') { static bool dw = false; dw = !dw; Listen::setDebugWav(dw); }
    else if (ch == 'M') { static int g = 2; g = g == 2 ? 4 : (g == 4 ? 1 : 2); Listen::setFillGain(g); }
    else if (ch == 'Y') { File f = SD.open("/skylar/listen-debug.wav"); if (f) { f.close(); dumpBase64("/skylar/listen-debug.wav"); } else Serial.println("no debug wav"); }
    else if (ch == 's') Speech::say("Hello, I am Skylar. It is good to see you.");
    else if (ch == 'S') Speech::say("I can record what I hear, take pictures, and remember where things are. Touch the top of my head when you want my attention.");
    else if (ch == '>') archiveScreen.step(+1);
    else if (ch == '<') archiveScreen.step(-1);
    else if (ch == 'q') { Log::printStats(); auto ck = Clock::now(); LOGF("clock: %04d-%02d-%02d %02d:%02d:%02d, set %d, %lu corrupt reads rejected", ck.date.year, ck.date.month, ck.date.date, ck.time.hours, ck.time.minutes, ck.time.seconds, (int)Clock::isSet(), (unsigned long)Clock::rejected()); }
    else if (ch == 'x') { static bool tr = false; tr = !tr; TopSensor::setTrace(tr); LOGF("zone trace %d", (int)tr); }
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
    else if (ch == 'V') { SD.remove("/skylar/replay.wav"); bool ok = SD.rename("/skylar/listen-debug.wav", "/skylar/replay.wav"); LOGF("kept debug wav as replay.wav: %d", (int)ok); }
    else if (ch == 'v') { static bool rp = false; rp = !rp; Listen::setReplay(rp ? "/skylar/replay.wav" : "", 1000); }
    else if (ch >= '5' && ch <= '8') { int k = ch - '5'; Listen::setExperiment(k & 1, k & 2); }
    else if (ch == '9') { static bool np = false; np = !np; Listen::setNoPause(np); }
    else if (ch == 'C') {                          // C:<id>:<phrase>  |  C:clear  |  C:apply  |  C:defaults
      String line = Serial.readStringUntil('\n'); line.trim();
      if (line.startsWith(":")) line = line.substring(1);
      if (line == "clear") Listen::clearScratch();
      else if (line == "apply") Listen::applyCommands(false);
      else if (line == "defaults") Listen::applyCommands(true);
      else { int sep = line.indexOf(':'); if (sep > 0) Listen::addScratch(line.substring(0, sep).toInt(), line.substring(sep + 1).c_str()); }
    }
    else if (ch == 'R' && Serial.peek() == ':') {   // R:<path>  replay that file on the next window; R: alone = mic
      Serial.read(); String path = Serial.readStringUntil('\n'); path.trim();
      Listen::setReplay(path.c_str(), 1000);
    }
    else if (ch == 'X' && Serial.peek() == ':') { Serial.read(); String path = Serial.readStringUntil('\n'); path.trim(); dumpBase64(path.c_str()); }
    else if (ch == 'T' && Serial.peek() == ':') { Serial.read(); String v = Serial.readStringUntil('\n'); sky_sr_set_threshold(v.toFloat()); }
    else if (ch == 'I') sky_sr_info();
    else if (ch == 'Z') { static bool rel = true; rel = !rel; M5StackChan.Motion.setAutoTorqueReleaseEnabled(rel); LOGF("auto torque release %d", (int)rel); }
    else if (ch == 'k') { M5StackChan.TouchSensor.recalibrate(); LOGF("top sensor recalibrated"); }
    else if (ch >= '0' && ch <= '7') { M5StackChan.TouchSensor.setSensitivity(SI12T_Type_Low, (SI12T_Sensitivity_Level)(ch - '0')); LOGF("top sensor sensitivity low/%c", ch); }
    else if (ch == 'T') M5StackChan.Motion.setTorqueEnabled(true);
    else if (ch == 'F') { static bool fr = true; fr = !fr; shell.setFramesEnabled(fr); LOGF("frames %d", (int)fr); }
    else if (ch == 'L') { static bool sl = true; sl = !sl; Log::setSdReady(sl && sdOk); LOGF("sd log %d", (int)sl); }
    else if (ch == 'B') { static int b = 128; b = b == 128 ? 255 : (b == 255 ? 64 : 128); M5StackChan.Display().setBrightness(b); LOGF("brightness %d", b); }
    else if (ch == '[' || ch == ']' || ch == '}') { int b = ch == '[' ? 64 : (ch == ']' ? 128 : 255); M5StackChan.Display().setBrightness(b); LOGF("brightness %d", b); }
  }
  profAdd(5, t0);
  profAdd(6, tLoop);
  profLoops++;
  if (now - profLast >= 5000) {
    profLast = now;
    char line[200]; int n = snprintf(line, sizeof line, "prof %lu loops:", (unsigned long)profLoops);
    for (auto& p : prof) { n += snprintf(line + n, sizeof line - n, " %s avg %lu max %lu |", p.name, (unsigned long)(p.totUs / (profLoops ? profLoops : 1)), (unsigned long)p.maxUs); p.maxUs = p.totUs = 0; }
    Serial.println(line);
    Serial.printf("prof last face draw %lu us, push %lu us\n", (unsigned long)Shell::lastDrawUs, (unsigned long)Shell::lastPushUs);
    profLoops = 0;
  }
  delay(Listen::isListening() ? 10 : 3);
}
