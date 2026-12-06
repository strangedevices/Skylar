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
#include "screens/RecorderScreen.h"
#include "screens/CameraScreen.h"
#include "screens/ArchiveScreen.h"
#include "screens/MemoryScreen.h"
#include "screens/HelpScreen.h"
#include "screens/InterviewScreen.h"
#include "screens/SettingsScreen.h"
#include "screens/DanceScreen.h"
#include "screens/NetworkScreen.h"
#include "core/Net.h"
#include "core/Agent.h"
#include "core/Mem.h"
#include "core/Memory.h"
#include "core/Eyes.h"
#include "core/Scribe.h"
#include "core/Web.h"
#include "core/Archive.h"
#include "core/VoiceCache.h"
#include "core/Settings.h"
#include "core/Interview.h"
#include "core/MoveSense.h"
#include "core/Recorder.h"
#include "core/Camera.h"
#include "core/Speech.h"
#include "core/Listen.h"
#include "core/Proximity.h"
#include "core/Range.h"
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
static MemoryScreen memoryScreen;
static NetworkScreen networkScreen;
static SettingsScreen settingsScreen;
static DanceScreen danceScreen;
static HelpScreen helpScreen;
static InterviewScreen interviewScreen;
static bool sdOk = false;
static uint32_t listenUntil = 0;
static uint32_t listenPendingAt = 0;

static void openListening() {
  if (Recorder::state() != Recorder::State::Idle || Speech::isSpeaking() || Agent::active()) return;
  if (Listen::start()) { listenUntil = millis() + 10000; faceScreen.setExpression(Expression::Curious, 8000); }
}

static void sayAny(std::initializer_list<const char*> opts);
static void handleCommand(int cmd);

static void speakTime() {
  auto dt = Clock::now();
  char s[64];
  if (dt.date.year < 2024) strcpy(s, "I do not know the time yet. Set my clock on the settings page.");
  else {
    int h = dt.time.hours % 12; if (h == 0) h = 12;
    snprintf(s, sizeof s, "It is %d %02d %s.", h, dt.time.minutes, dt.time.hours < 12 ? "A M" : "P M");
  }
  Speech::say(s, false);                    // changes every minute: always the local voice
}

// Every attention source comes through here. A dance in progress is stopped by
// attention once it has run its minimum time; before that, attention is ignored.
static void raiseAttention(const char* source) {
  if (Personality::asleep()) { if (Personality::wake()) LOGF("attention (%s) woke Skylar", source); return; }
  // A tap during an interview's set-up moves aborts it.
  if (Interview::sensesSuspended()) return;      // interview countdown: only the on-screen stop button cancels
  // Servo power coming back at the end of a conversation twitches the head and can register as a tap:
  // attention in that moment would start another (paid) conversation by itself.
  if (Agent::endedMs() && millis() - Agent::endedMs() < 4000) { LOGF("attention (%s) ignored: a conversation just ended", source); return; }
  // In a conversation with the online agent a tap cuts its speech short; otherwise it changes nothing.
  if (Agent::active()) { Personality::noteActivity(); if (Agent::state() == Agent::State::Speaking) { Agent::interrupt(); Agent::context("The person just tapped you to stop you talking."); } return; }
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
  faceScreen.attention(); shell.goTo(0);
  // Fall forward: online, attention opens a conversation with the agent (it
  // closes itself when nobody speaks). Offline, the local listening window.
  if (Net::online() && Agent::configured() && Agent::start(true)) faceScreen.setExpression(Expression::Thinking, 3000);
  else openListening();
}

// The talk button: start a conversation with the online agent, or end the one in progress.
static void toggleTalk() {
  if (Agent::active()) { Agent::stop(""); faceScreen.setExpression(Expression::Happy, 1200); return; }
  if (Personality::asleep() || Interview::active() || Dance::active()) return;
  if (Speech::isSpeaking()) Speech::stop();
  Personality::noteActivity();
  if (Agent::start()) { shell.goTo(0); faceScreen.setExpression(Expression::Thinking, 4000); return; }
  faceScreen.setExpression(Expression::Thinking, 2000);
  if (!Agent::configured()) sayAny({"I have nobody to call. Put an agent in my config file.", "No agent set up yet."});
  else if (!Net::online()) sayAny({"I am not online right now.", "No internet, so it is just me.", "I cannot reach anyone at the moment."});
  else sayAny({"Not just now.", "Give me a moment first."});
}

// What the agent can be told about the body it is in. Kept to plain sentences:
// it goes to a language model, not a parser.
static void bodyState(char* out, size_t n) {
  static const char* kZone[] = {"nothing within 20 cm", "something 10 to 20 cm away", "something 5 to 10 cm away", "something closer than 5 cm"};
  int light = Proximity::ambient();
  auto dt = Clock::now();
  // With the range sensor fitted the agent gets the measured distance, not a zone: the zones stop at
  // 20 cm and leave out anything that has stood still for a minute, which is right for deciding
  // whether someone wants attention and wrong for answering "how close is that?".
  char front[200];
  if (Range::ok()) {
    int mm = Range::mm();
    if (mm < 0) snprintf(front, sizeof front, "your distance sensor finds nothing within about 2 metres straight ahead");
    else if (mm < 100) snprintf(front, sizeof front, "your distance sensor measures something %d millimetres away, right in front of you", mm);
    else snprintf(front, sizeof front, "your distance sensor measures the nearest thing straight ahead at %d centimetres", (mm + 5) / 10);
    size_t k = strlen(front);
    snprintf(front + k, sizeof front - k, " (the sensor is on the left of your head and sees a narrow cone where your face points, so it misses things off to the side)");
  } else snprintf(front, sizeof front, "%s", kZone[(int)Proximity::zone()]);
  snprintf(out, n, "Head yaw %d degrees (0 is straight ahead, positive is your left), pitch %d degrees (resting %d; 5 looks down, 85 looks straight up). "
           "In front of your face: %s. The room is %s. Your screen shows the %s page. Battery %d percent, %s. Local time %02d:%02d. Volume %d of 255.",
           Gimbal::yaw(), Gimbal::pitch(), Gimbal::pitchHome(), front, light < 60 ? "dark" : (light < 300 ? "dim" : "bright"),
           shell.current() ? shell.current()->name() : "?", (int)M5.Power.getBatteryLevel(), Personality::onUsbPower() ? "on USB power" : "running on battery",
           dt.time.hours, dt.time.minutes, Settings::volume());
}

static void deviceStatus(char* out, size_t n) {
  // The index is kept up to date as things are made and deleted: no read of the card here (it used to take seconds, mid-conversation).
  int photos = 0, recs = 0;
  for (auto& it : Archive::items()) { if (it.kind == Archive::Kind::Image) ++photos; else ++recs; }
  int rssi = Net::rssi();
  snprintf(out, n, "Wi-Fi %s, signal %d dBm (%s). Clock %s. On the card: %d photos and %d recordings. Fixed phrases in your voice: %s. "
           "Free memory: %u KB internal, %u KB extended. Running for %lu minutes. Battery %d percent, %s.",
           Net::online() ? "online" : "not online", rssi, rssi > -60 ? "strong" : (rssi > -75 ? "fair" : "weak"), Net::timeSynced() ? "set from the network" : "not synced",
           photos, recs, VoiceCache::statusText(), (unsigned)(Net::internalFreeNow() / 1024), (unsigned)(ESP.getFreePsram() / 1024),
           (unsigned long)(millis() / 60000), (int)M5.Power.getBatteryLevel(), Personality::onUsbPower() ? "on USB power" : "running on battery");
}

// ---- Eyes: photos into words (core/Eyes). Who asked decides where the answer goes. ----
enum { kEyesBackground = 1, kEyesSerial = 2, kEyesAgent = 3 };
static char eyesCallId[72] = "";            // the agent's tool call waiting for a description
static bool eyesAsked = false;              // the request carried a question: the answer is not a general description
static char eyesPending[96] = "";           // newest photo not yet described (background)

static bool eyesStart(const char* path, const char* question, int who) {
  if (!Eyes::describe(path, question, who)) return false;
  eyesAsked = question && question[0];
  if (!strcmp(path, eyesPending)) eyesPending[0] = 0;
  return true;
}
// The most recent photo: this run's, else the newest image on the card.
static bool newestPhoto(char* out, size_t n) {
  if (Camera::lastSaved()[0]) { strncpy(out, Camera::lastSaved(), n - 1); out[n - 1] = 0; return true; }
  for (auto& it : Archive::items()) if (it.kind == Archive::Kind::Image) { strncpy(out, it.path, n - 1); out[n - 1] = 0; return true; }
  return false;
}
// ---- Scribe: recordings into words (core/Scribe) ----
static char scribePending[96] = "";         // a recording just made, waiting to be transcribed
static int forcedGate = -1;                 // bench: G:gate:1 / G:gate:0 hold the close-talk gate open or shut, G:gate:x gives it back to the sensors
// The newest recording on the card, as the path of its WAV.
static bool newestRecording(char* out, size_t n) {
  if (Recorder::lastWav()[0] && SD.exists(Recorder::lastWav())) { strncpy(out, Recorder::lastWav(), n - 1); out[n - 1] = 0; return true; }   // made this run
  // Otherwise the latest dated folder, found by name: a full archive scan takes seconds
  // and this is asked for in the middle of a conversation.
  auto newestIn = [](const char* dir, char* best, size_t bn) {
    best[0] = 0;
    File d = SD.open(dir);
    if (!d) return;
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
      const char* nm = f.name(); const char* slash = strrchr(nm, '/'); if (slash) nm = slash + 1;
      if (f.isDirectory() && isdigit((uint8_t)nm[0]) && strcmp(nm, best) > 0) { strncpy(best, nm, bn - 1); best[bn - 1] = 0; }
    }
    d.close();
  };
  char day[24], dayPath[64], session[40];
  newestIn("/skylar/recordings", day, sizeof day);
  if (day[0]) {
    snprintf(dayPath, sizeof dayPath, "/skylar/recordings/%s", day);
    newestIn(dayPath, session, sizeof session);
    if (session[0]) { snprintf(out, n, "%s/%s/audio.wav", dayPath, session); if (SD.exists(out)) return true; }
  }
  // Only recordings made with the clock unset: fall back to the archive's order.
  for (auto& it : Archive::items()) if (it.kind == Archive::Kind::Recording) { snprintf(out, n, "%s/audio.wav", it.path); return true; }
  return false;
}// What the last recording said, for the agent. Starts the transcription if there is none yet.
static void lastRecordingText(char* out, size_t n) {
  char wav[112];
  if (!newestRecording(wav, sizeof wav)) { snprintf(out, n, "there are no recordings on the card"); return; }
  char p[112]; Scribe::transcriptPath(wav, p, sizeof p);
  File f = SD.open(p, FILE_READ);
  if (f) {
    int k = snprintf(out, n, "The most recent recording (%s). ", wav);
    size_t got = f.read((uint8_t*)out + k, n - 1 - k); out[k + got] = 0;
    if (f.available()) snprintf(out + n - 60, 60, " ... (the transcript goes on; this is the first part)");
    f.close();
    return;
  }
  if (Scribe::busy() && !strcmp(Scribe::current(), wav)) { snprintf(out, n, "the most recent recording is being transcribed right now (%d percent sent): ask again in a little while", (int)(Scribe::progress() * 100)); return; }
  if (Scribe::start(wav)) snprintf(out, n, "the most recent recording had not been transcribed; that has just been started and takes roughly a quarter of the recording's length. Ask again shortly");
  else snprintf(out, n, "the most recent recording has no transcript and one could not be started just now (%s)", Scribe::statusText());
}

// The agent's skylar_eyes tool. Looking takes a few seconds: the result is sent when the description arrives.
static void eyesAction(const Agent::Call& c, char* big, size_t bigLen) {
  Personality::noteActivity();
  if (!strcmp(c.action, "recently_seen")) { Memory::recallSeen(c.days, big, bigLen); Agent::actionResult(c.id, big); return; }
  if (!Eyes::configured()) { Agent::actionResult(c.id, "your eyes are not set up, so you cannot describe photos yet", true); return; }
  if (Eyes::busy()) { Agent::actionResult(c.id, "you are still working out the last photo: try again in a few seconds", true); return; }
  char path[96] = "";
  if (!strcmp(c.action, "look_now")) {
    uint32_t before = Camera::savedCount();
    Recorder::grabNow();
    if (Camera::savedCount() == before) { Agent::actionResult(c.id, "the camera did not give a photo", true); return; }
    strncpy(path, Camera::lastSaved(), sizeof path - 1);
  } else if (!strcmp(c.action, "last_photo")) {
    if (!newestPhoto(path, sizeof path)) { Agent::actionResult(c.id, "there are no photos yet", true); return; }
    if (!c.text[0] && Memory::seenFor(path, big, bigLen)) { Agent::actionResult(c.id, big); return; }
  } else { Agent::actionResult(c.id, "unknown eyes action", true); return; }
  if (!eyesStart(path, c.text, kEyesAgent)) { Agent::actionResult(c.id, "could not send the photo to be described", true); return; }
  strncpy(eyesCallId, c.id, sizeof eyesCallId - 1);
}

// Local actions asked for by the online agent. Head moves need servo power,
// which is off during a conversation (it chirps into the microphones): it is
// switched on for the move and off again a couple of seconds later.
static int agentMoveCmd = -1;
static uint32_t agentMoveAt = 0, agentPowerOffAt = 0;
static int agentAfterCmd = -2;             // -2 nothing; -1 hang up once the agent has finished speaking; else hang up, then run this command

// Every local voice command is also an action the agent can ask for, so the
// conversation is the voice interface when Skylar is online. "After" actions
// need the audio path or the servos for a while: the agent says a short
// goodbye, the conversation ends, and then they run.
static void agentAction(const char* id, const char* action) {
  enum { Now, Move, After };
  static const struct { const char* name; int cmd; int how; } kActs[] = {
    {"look_up", Listen::CMD_HEAD_UP, Move}, {"look_down", Listen::CMD_HEAD_DOWN, Move}, {"look_left", Listen::CMD_HEAD_LEFT, Move},
    {"look_right", Listen::CMD_HEAD_RIGHT, Move}, {"look_at_me", Listen::CMD_LOOK_AT_ME, Move},
    {"take_photo", Listen::CMD_PHOTO, Now}, {"show_last_photo", Listen::CMD_SHOW_PHOTO, Now},
    {"volume_up", Listen::CMD_LOUDER, Now}, {"volume_down", Listen::CMD_QUIETER, Now},
    {"mute_local_voice", Listen::CMD_MUTE, Now}, {"unmute_local_voice", Listen::CMD_UNMUTE, Now},
    {"show_face", Listen::CMD_FACE, Now}, {"show_log", Listen::CMD_LOG, Now}, {"show_help", Listen::CMD_HELP, Now},
    {"open_camera", Listen::CMD_OPEN_CAMERA, Now}, {"open_recorder", Listen::CMD_OPEN_RECORDER, Now},
    {"open_archive", Listen::CMD_OPEN_ARCHIVE, Now}, {"open_settings", Listen::CMD_OPEN_SETTINGS, Now},
    {"open_dance_page", Listen::CMD_OPEN_DANCE, Now},
    {"start_recording", Listen::CMD_RECORD, After}, {"play_last_recording", Listen::CMD_PLAY, After},
    {"start_interview", Listen::CMD_INTERVIEW, After}, {"look_around", Listen::CMD_LOOK_AROUND, After},
    {"dance", Listen::CMD_DANCE, After}, {"go_to_sleep", Listen::CMD_SLEEP, After},
  };
  Personality::noteActivity();
  if (!strcmp(action, "get_time")) {
    auto dt = Clock::now(); char t[64];
    snprintf(t, sizeof t, "%04d-%02d-%02d %02d:%02d local time", dt.date.year, dt.date.month, dt.date.date, dt.time.hours, dt.time.minutes);
    Agent::actionResult(id, t); return;
  }
  if (!strcmp(action, "get_body_state")) { char t[700]; bodyState(t, sizeof t); Agent::actionResult(id, t); return; }
  if (!strcmp(action, "get_status")) { char t[420]; deviceStatus(t, sizeof t); Agent::actionResult(id, t); return; }
  if (!strcmp(action, "open_network")) { shell.goToScreen(&networkScreen); Agent::actionResult(id, "done"); return; }
  if (!strcmp(action, "check_battery")) {
    char t[96]; bool usb = Personality::onUsbPower();
    snprintf(t, sizeof t, "battery %d percent, %s", (int)M5.Power.getBatteryLevel(),
             usb ? (M5.Power.isCharging() ? "on USB power and charging" : "on USB power, not charging") : "running on battery");
    Agent::actionResult(id, t); return;
  }
  if (!strcmp(action, "end_conversation")) { agentAfterCmd = -1; Agent::actionResult(id, "will hang up once you have said goodbye"); return; }
  for (auto& a : kActs) if (!strcmp(action, a.name)) {
    if (a.how == Move) {
      Gimbal::setPowered(true);
      agentMoveCmd = a.cmd; agentMoveAt = millis() + 400; agentPowerOffAt = millis() + 2600;
      Agent::actionResult(id, "done");
    } else if (a.how == Now) {
      handleCommand(a.cmd);
      Agent::actionResult(id, "done");
    } else {
      agentAfterCmd = a.cmd;
      Agent::actionResult(id, "starting as soon as this conversation ends: say one short goodbye and nothing else");
    }
    return;
  }
  LOGF("agent: unknown action %s", action);
  Agent::actionResult(id, "unknown action", true);
}
// Pick one of a few lines so replies do not sound canned.
static void sayAny(std::initializer_list<const char*> opts) {
  for (auto o : opts) VoiceCache::want(o);         // all the variants, so the ones not picked get cached too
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
    case Listen::CMD_SLEEP: if (Recorder::state() == Recorder::State::Idle && !Interview::active()) { shell.goTo(0); Personality::sleep(); } break;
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

// Internal RAM left after each start-up stage (it is the scarce resource; see docs/hardware.md).
static uint32_t stageFree = 0;
static void stage(const char* name) {
  uint32_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  LOGF("ram: %-12s %4u KB free (%+d KB), largest block %u KB", name, (unsigned)(f / 1024), stageFree ? (int)((int32_t)f - (int32_t)stageFree) / 1024 : 0, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  stageFree = f;
}

void setup() {
  Mem::begin();
  M5StackChan.begin();
  // The UI loop must win over the ESP-SR feed/detect tasks (priority 5): it is
  // light (touch polling, a face frame every 66-125 ms) and they take the rest.
  vTaskPrioritySet(nullptr, 6);
  Serial.setRxBufferSize(4096);         // the web app over the cable sends whole texts on one line; the default 256 bytes cut a profile short.
                                        // Internal RAM: 16 KB here took the start-up low from 33 KB to 15 KB, so the sender paces long lines instead.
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
  stage("bsp+sd+config");
  Settings::begin();                    // volume, mic gain and dance settings from flash
  faceScreen.setMuted(Settings::locked());   // a locked Skylar stays locked through a restart (in a bag, say)
  stage("settings");
  Gimbal::begin(config.pitchHome);
  Recorder::begin();
  LOGF("mic: magnification %d, spk rate %lu", (int)M5.Mic.config().magnification, (unsigned long)M5.Speaker.config().sample_rate);
  stage("gimbal+rec");
  Camera::begin();
  stage("camera");
  VoiceCache::begin();
  stage("voicecache");
  Memory::begin();
  stage("memory");
  Eyes::begin();
  Scribe::begin();
  Speech::begin();
  stage("speech");
  Proximity::begin();
  Range::begin();
  Personality::begin(&faceScreen);
  stage("prox+pers");
  Net::begin();                         // Wi-Fi from the card's config, in the background
  stage("net task");
  Leds::begin();
  MoveSense::begin();
  Dance::begin(&faceScreen);
  stage("leds+imu+dance");
  Listen::begin();
  stage("listen (sr)");
  TopSensor::begin();

  stage("topsensor");
  shell.addScreen(&faceScreen);
  shell.addScreen(&recorderScreen);
  shell.addScreen(&interviewScreen);
  shell.addScreen(&danceScreen);
  shell.addScreen(&cameraScreen);
  shell.addScreen(&archiveScreen);
  shell.addScreen(&memoryScreen);
  shell.addScreen(&networkScreen);
  shell.addScreen(&settingsScreen);
  shell.addScreen(&helpScreen);
  shell.addScreen(&logScreen);
  shell.setTier(Tier::Local);
  shell.begin(d);
  Web::begin(&shell);
  stage("shell");
  M5.Speaker.tone(660, 80); delay(100); M5.Speaker.tone(880, 120);
  LOGF("ready: psram %u KB free, bat %d%%", (unsigned)(ESP.getFreePsram() / 1024), M5.Power.getBatteryLevel());
  if (Settings::locked()) { Speech::setMuted(true); Proximity::setLocked(true); }   // before the greeting: locked means silent from the start
  if (sdOk) Archive::refresh();          // read in the background from here: the Archive page never waits for it
  Personality::event(Personality::Event::Boot);
}

// Loop profiler: max and average microseconds per section. Off by default;
// serial 'f' toggles a report every five seconds.
struct Prof { const char* name; uint32_t maxUs, totUs; };
static Prof prof[] = { {"bsp", 0, 0}, {"senses", 0, 0}, {"audio", 0, 0}, {"shell", 0, 0}, {"loop", 0, 0} };
static uint32_t profLoops = 0, profLast = 0;
static bool profOn = false;
static inline void profAdd(int i, uint32_t t0) { uint32_t d = micros() - t0; prof[i].totUs += d; if (d > prof[i].maxUs) prof[i].maxUs = d; }

static void listTree(const char* dir, int depth) {
  File d = SD.open(dir); if (!d) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    Serial.printf("%*s%s%s %lu\n", depth * 2, "", f.name(), f.isDirectory() ? "/" : "", (unsigned long)f.size());
    if (f.isDirectory() && depth < 4) { char sub[128]; snprintf(sub, sizeof sub, "%s/%s", dir, f.name()); listTree(sub, depth + 1); }
  }
  d.close();
}

// Serial console for bench work. Single keys, or KEY:argument ended by a newline.
// See docs/hardware.md, "Serial console".
static void serialConsole() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    auto arg = [&]() { String v; if (Serial.peek() == ':') { Serial.read(); v = Serial.readStringUntil('\n'); v.trim(); } return v; };
    switch (ch) {
      case '?': Serial.println("r log | q status | a attention | g talk to the agent | K listen | P:<pitch> Y:<text> say | H:<id> command | n p screens | j look | ! dance | f profiler | t sr trace | x zone trace | Z capture windows | R:<wav> replay | C:<id>:<phrase> C:clear C:apply C:defaults | T:<thr> | A:<n> N:<n> prox | X:<path> dump | V:<from>|<to> rename | D list card | I range sensor | G:<wav> G:text:<sentence> agent bench | E eyes | S transcription | M:<command> memory (M:help) | W:op=... web page operation. See docs/hardware.md, Serial console"); break;
      case 'r': Serial.println("--- log dump ---"); for (int i = 0; i < Log::count(); ++i) Serial.println(Log::line(i)); Serial.println("--- end ---"); break;
      case 'q': {
        auto ck = Clock::now();
        LOGF("status: %s, clock %04d-%02d-%02d %02d:%02d:%02d (set %d, %lu bad reads), bat %d%% usb %d, psram %u KB", Personality::stateName(), ck.date.year, ck.date.month, ck.date.date,
             ck.time.hours, ck.time.minutes, ck.time.seconds, (int)Clock::isSet(), (unsigned long)Clock::rejected(), M5.Power.getBatteryLevel(), (int)Personality::onUsbPower(), (unsigned)(ESP.getFreePsram() / 1024));
        LOGF("status: prox %d (baseline %d, level %.2f, attention +%d), light %d, yaw %d pitch %d (rest %d), volume %d, mic gain %d", Proximity::raw(), Proximity::base(), Proximity::level(),
             Proximity::attentionAt(), Proximity::ambient(), Gimbal::yaw(), Gimbal::pitch(), Gimbal::pitchHome(), Settings::volume(), Settings::micGain());
        LOGF("status: net %s %s, ip %s, rssi %d, internal RAM free %u KB (before radio %u KB, min ever %u KB)", Net::stateName(), Net::ssidPlain(), Net::ip().c_str(), Net::rssi(), (unsigned)(Net::internalFreeNow() / 1024), (unsigned)(Net::internalFreeBefore() / 1024), (unsigned)(Net::internalMinEver() / 1024));
        LOGF("status: agent %s (%s)%s%s", Agent::stateName(), Agent::configured() ? (config.elevenApiKey.length() ? "id and key in config" : "id in config, no key") : "not configured", Agent::lastError()[0] ? ", last ended: " : "", Agent::lastError());
        LOGF("status: voice %s", VoiceCache::statusText());
        if (Range::ok()) LOGF("status: range %d mm (ToF on port A, %lu readings)", Range::mm(), (unsigned long)Range::readings());
        LOGF("status: remembers %s", Memory::statusText());
        LOGF("status: eyes %s", Eyes::statusText());
        LOGF("status: scribe %s", Scribe::statusText());
        LOGF("status: memory internal %u KB free (largest block %u KB, lowest ever %u KB), PSRAM %u KB free, TLS in PSRAM %u KB", (unsigned)(Mem::internalFree() / 1024),
             (unsigned)(Mem::internalLargest() / 1024), (unsigned)(Net::internalMinEver() / 1024), (unsigned)(ESP.getFreePsram() / 1024), (unsigned)(Mem::tlsInPsram() / 1024));
        Log::printStats();
        break;
      }
      case 'a': Personality::noteActivity(); raiseAttention("serial"); break;
      case 'g': toggleTalk(); break;                                                       // start or end a conversation with the online agent (uses paid minutes)
      case 'K': openListening(); break;
      case 'P': { String v = arg(); if (v.length()) { Settings::setVoicePitch(v.toInt()); LOGF("voice pitch %d", Settings::voicePitch()); } break; }   // P:<50..200>
      case 'Y': { String v = arg(); if (v.length()) Speech::say(v.c_str(), false); break; }                                                                  // Y:<text> say it
      case 'H': { String v = arg(); if (v.length()) handleCommand(v.toInt()); break; }      // inject a voice command by id
      case 'n': shell.next(); break;
      case 'p': shell.prev(); break;
      case 'j': Personality::lookNow(); break;
      case '!': shell.goTo(0); Dance::start(); break;
      case 'f': profOn = !profOn; LOGF("profiler %d", (int)profOn); break;
      case 't': { static bool tr = false; tr = !tr; sky_sr_set_trace(tr); LOGF("sr trace %d", (int)tr); break; }
      case 'x': { static bool tr = false; tr = !tr; TopSensor::setTrace(tr); LOGF("zone trace %d", (int)tr); break; }
      case 'Z': { static bool dw = false; dw = !dw; Listen::setDebugWav(dw); break; }
      case 'R': Listen::setReplay(arg().c_str(), 1000); break;                            // R:<path> next windows replay that file; R: alone = microphone
      case 'C': {                                                                          // C:<id>:<phrase> | C:clear | C:apply | C:defaults
        String line = arg();
        if (line == "clear") Listen::clearScratch();
        else if (line == "apply") Listen::applyCommands(false);
        else if (line == "defaults") Listen::applyCommands(true);
        else { int sep = line.indexOf(':'); if (sep > 0) Listen::addScratch(line.substring(0, sep).toInt(), line.substring(sep + 1).c_str()); }
        break;
      }
      case 'T': { String v = arg(); if (v.length()) sky_sr_set_threshold(v.toFloat()); break; }
      case 'A': { String v = arg(); if (v.length()) Proximity::setAttentionCount(v.toInt()); break; }
      case 'N': { String v = arg(); if (v.length()) Proximity::setNoticeCount(v.toInt()); break; }
      case 'X': { String v = arg(); if (v.length()) dumpBase64(v.c_str()); break; }
      case 'G': { String v = arg(); if (v == "trace") { static bool tr = false; tr = !tr; Agent::setTrace(tr); LOGF("agent trace %d", (int)tr); } else if (v.startsWith("gate:")) { forcedGate = v[5] == '1' ? 1 : (v[5] == '0' ? 0 : -1); LOGF("agent: gate %s", forcedGate < 0 ? "from the sensors" : (forcedGate ? "held open" : "held shut")); } else if (v.startsWith("text:")) { String s = v.substring(5); char p[64]; VoiceCache::want(s.c_str()); if (VoiceCache::find(s.c_str(), p, sizeof p)) Agent::setReplay(p, 1); else LOGF("agent: that sentence is being fetched as speech, send it again in a few seconds"); } else Agent::setReplay(v.c_str()); break; }   // G:<wav> the agent hears this file; G:trace logs every message
      case 'I': { String v = arg(); if (v == "trace") { static bool tr = false; tr = !tr; Range::setTrace(tr); } else Range::scan(); break; }   // I scans PORT.A; I:trace logs the ToF distance
      case 'E': {                                                                          // E status | E:id:<agent id> | E:bg:0|1 | E:look[:question] | E:last[:question] | E:seen
        String v = arg();
        if (v.startsWith("id:")) Eyes::setAgentId(v.substring(3).c_str());
        else if (v.startsWith("bg:")) Eyes::setBackground(v.substring(3).toInt() != 0);
        else if (v.startsWith("look") || v.startsWith("last")) {
          char path[96] = ""; String q = v.length() > 5 ? v.substring(5) : String();
          if (v.startsWith("look")) { uint32_t before = Camera::savedCount(); Recorder::grabNow(); if (Camera::savedCount() != before) strncpy(path, Camera::lastSaved(), sizeof path - 1); }
          else newestPhoto(path, sizeof path);
          if (!path[0]) LOGF("eyes: no photo");
          else if (!eyesStart(path, q.c_str(), kEyesSerial)) LOGF("eyes: not started (%s)", Eyes::statusText());
        } else if (v == "seen") { static char* t = nullptr; if (!t) t = (char*)heap_caps_malloc(2300, MALLOC_CAP_SPIRAM); if (t) { Memory::recallSeen(-1, t, 2300); Serial.println("--- seen ---"); for (size_t i = 0, n = strlen(t); i < n; i += 64) { Serial.write((const uint8_t*)t + i, std::min<size_t>(64, n - i)); delay(4); } Serial.println("--- end ---"); } }
        else LOGF("eyes: %s", Eyes::statusText());
        break;
      }
      case 'S': {                                                                          // S status | S:last | S:<wav path> | S:auto:0|1 | S:stop | S:show (the newest transcript)
        String v = arg(); char wav[112] = "";
        if (v.startsWith("auto:")) Scribe::setAutomatic(v.substring(5).toInt() != 0);
        else if (v == "stop") Scribe::cancel("asked to");
        else if (v == "show") {
          char p[112];
          if (newestRecording(wav, sizeof wav)) { Scribe::transcriptPath(wav, p, sizeof p); File f = SD.open(p, FILE_READ); Serial.printf("--- transcript %s ---\n", p);
            if (f) { char b[64]; int n; while ((n = f.read((uint8_t*)b, sizeof b)) > 0) { Serial.write((const uint8_t*)b, n); delay(4); } f.close(); } else Serial.println("(none)");
            Serial.println("--- end ---"); }
        } else if (v == "last" || v.startsWith("/")) {
          if (v == "last") newestRecording(wav, sizeof wav); else strncpy(wav, v.c_str(), sizeof wav - 1);
          if (!wav[0] || !Scribe::start(wav)) LOGF("scribe: not started (%s)", Scribe::statusText());
        } else LOGF("scribe: %s", Scribe::statusText());
        break;
      }
      case 'V': {                                                                          // V:<from>|<to> rename a file on the card (a restart re-reads the memory index)
        String v = arg(); int bar = v.indexOf('|');
        if (bar > 0) { String from = v.substring(0, bar), to = v.substring(bar + 1); bool ok = SD.exists(from) && !SD.exists(to) && SD.rename(from, to); LOGF("card: %s -> %s %s", from.c_str(), to.c_str(), ok ? "renamed" : "NOT renamed"); }
        break;
      }
      case 'W': {                                                                          // W:op=...&name=value  one web-app operation over the cable (scripts/web.ps1)
        String r = Web::api(arg());
        Serial.println("--- web ---");
        for (size_t i = 0, n = r.length(); i < n; i += 128) { Serial.write((const uint8_t*)r.c_str() + i, std::min<size_t>(128, n - i)); delay(2); }
        Serial.println("\n--- end ---");
        break;
      }
      case 'M': Memory::console(arg()); break;                                             // M:list and friends: what Skylar remembers
      case 'D': Serial.println("--- /skylar ---"); listTree("/skylar", 0); Serial.println("--- end ---"); break;
      default: break;
    }
  }
}

void loop() {
  uint32_t tLoop = micros();
  uint32_t t0 = micros();
  M5StackChan.update();          // also runs M5.update() for touch and power
  profAdd(0, t0);
  uint32_t now = millis();

  // ---- Senses ----
  t0 = micros();
  // Top touch sensor: swipe front to back = look up; back to front or a firm hold = look down.
  // A plain tap does nothing: the sensor reports phantom taps whenever the head is driven,
  // tipped back or the servo supply switches, and each one opened a (paid) conversation.
  auto topEv = TopSensor::update(now);
  if (Interview::sensesSuspended()) topEv = TopSensor::Event::None;   // suspended for the interview countdown and pose
  // With the head tipped right back for an interview the top sensor gives weak
  // phantom touches (intensity 2, about one a second). Only a firm tap counts there.
  if (Interview::step() == Interview::Step::Recording && topEv != TopSensor::Event::None && TopSensor::lastMax() < 3) {
    topEv = TopSensor::Event::None;
  }
  if (topEv != TopSensor::Event::None && topEv != TopSensor::Event::Click) Personality::noteActivity();
  switch (topEv) {
    case TopSensor::Event::Click: break;
    case TopSensor::Event::SwipeForward: if (!Dance::active()) Gimbal::nudgePitch(+10); break;
    case TopSensor::Event::SwipeBackward: if (!Dance::active()) Gimbal::nudgePitch(-10); break;
    case TopSensor::Event::Hold:
      if (Interview::step() == Interview::Step::Recording) raiseAttention("top hold");   // a firm press, short or long, stops an interview
      else if (!Dance::active()) Gimbal::nudgePitch(-10);                               // reliable fallback for look down
      break;
    default: break;
  }
  // Proximity: continuous face and LED reaction, and approach attention.
  Proximity::update(now);
  Range::update(now);
  const bool numb = Personality::asleep() || Interview::sensesSuspended();
  faceScreen.setInterest(numb ? 0 : Proximity::level());
  Leds::setLevel(numb ? 0 : Proximity::level());
  Leds::update(now);
  {
    static uint32_t lastLcdTouch = 0;
    if (M5.Touch.getCount() > 0) lastLcdTouch = now;
    if (Proximity::approached()) {
      // Attention by approach only on the Face screen and not while the LCD is
      // being touched. A recording, on any screen, is stopped by it.
      bool onFace = shell.current() == &faceScreen;
      bool touching = now - lastLcdTouch < 700;
      bool recording = Recorder::state() == Recorder::State::Recording;
      LOGF("prox: approach (count %d, %d mm)%s", Proximity::raw(), Range::mm(), recording ? ", recording" : (!onFace ? ", ignored: not on Face" : (touching ? ", ignored: screen touch" : "")));
      if (recording) raiseAttention("approach"); else if (onFace && !touching) { Leds::flash(120, 120, 120, 250); raiseAttention("approach"); }
    }
  }
  // Being moved or turned by someone.
  if (Dance::active()) MoveSense::suppress(1000);
  MoveSense::update(now);
  { float deg; auto mv = MoveSense::poll(deg);
    if (mv == MoveSense::Event::Moved) { Personality::moved(); Agent::context("Your body was just picked up or pushed."); }
    else if (mv == MoveSense::Event::Turned) { Personality::turned(deg); char t[80]; snprintf(t, sizeof t, "Your body was just turned on its base by about %d degrees.", (int)deg); Agent::context(t); } }
  if (faceScreen.takeCentreTap()) raiseAttention("face tap");
  if (faceScreen.takeSleepRequest()) { if (Agent::active()) Agent::stop("going to sleep"); Personality::sleep(); }
  if (faceScreen.takeSnapRequest()) Recorder::grabNow();
  if (faceScreen.takeTalkRequest()) toggleTalk();
  if (M5.Touch.getCount() > 0) { if (Personality::asleep()) raiseAttention("touch"); else Personality::noteActivity(); }
  profAdd(1, t0);

  // ---- Behaviours ----
  Dance::update(now);
  Interview::update(now);
  Settings::update(now);
  Net::update(now);
  VoiceCache::update(now);
  VoiceCache::setAllowed(Net::online() && !Agent::active() && !Listen::isListening() && Recorder::state() == Recorder::State::Idle &&
                         !Interview::active() && !Camera::isLive() && !Personality::asleep());
  Memory::update(now);
  Web::update(now);
  // The card index is read in slices, and not while audio is being captured or played from the card.
  Archive::update(now, !Agent::active() && !Listen::isListening() && Recorder::state() == Recorder::State::Idle && !Interview::active() && !Camera::isLive());
  Memory::setAllowed(Net::online() && !Agent::active() && !Listen::isListening() && Recorder::state() == Recorder::State::Idle &&
                     !Interview::active() && !Camera::isLive() && !Speech::isSpeaking());
  shell.setTier(Net::online() ? Tier::Online : Tier::Local);
  if (danceScreen.takeStart()) { shell.goTo(0); Dance::start(); }
  { auto ps = Personality::state();
    Gimbal::update(now, (ps == Personality::State::Idle || ps == Personality::State::Attentive) && !Dance::active() && !Interview::active()); }
  Speech::setMuted(faceScreen.muted());           // "lock": no speech and no proximity, for carrying Skylar about
  Proximity::setLocked(faceScreen.muted());
  Settings::setLocked(faceScreen.muted());
  if (listenPendingAt && (int32_t)(millis() - listenPendingAt) >= 0) { listenPendingAt = 0; if (!Dance::active()) openListening(); }

  // ---- Audio, camera, log ----
  t0 = micros();
  Recorder::update(now);
  Camera::update(now);
  Log::update(now);
  Speech::update(now);
  { static Agent::State was = Agent::State::Idle;
    Agent::update(now);
    { static Agent::Call c;
      static char* big = nullptr; constexpr size_t kBig = 2300;
      if (!big) big = (char*)heap_caps_malloc(kBig, MALLOC_CAP_SPIRAM);
      while (Agent::pollCall(c)) {
        if (!strcmp(c.tool, "skylar_memory") && big && !strcmp(c.action, "last_recording")) { Personality::noteActivity(); lastRecordingText(big, kBig); Agent::actionResult(c.id, big); }
        else if (!strcmp(c.tool, "skylar_memory") && big) { Personality::noteActivity(); bool ok = Memory::tool(c.action, c.text, c.days, big, kBig); Agent::actionResult(c.id, big, !ok); }
        else if (!strcmp(c.tool, "skylar_eyes") && big) eyesAction(c, big, kBig);
        else agentAction(c.id, c.action);
      }
      // Eyes: a new photo in the images folder waits to be described; a finished description goes to whoever asked.
      { static uint32_t photosSeen = 0, lastBackground = 0;
        if (Camera::savedCount() != photosSeen) { photosSeen = Camera::savedCount(); if (!strncmp(Camera::lastSaved(), "/skylar/images/", 15)) strncpy(eyesPending, Camera::lastSaved(), sizeof eyesPending - 1); }
        int who; bool ok; char epath[96];
        if (big && Eyes::poll(who, ok, big, kBig, epath, sizeof epath)) {
          if (ok && !eyesAsked) Memory::seen(epath, big);
          // A background description that failed (one did when the camera started mid-upload) gets one more try later.
          { static char retried[96] = ""; if (!ok && who == kEyesBackground && strcmp(retried, epath)) { strncpy(retried, epath, sizeof retried - 1); strncpy(eyesPending, epath, sizeof eyesPending - 1); } }
          if (who == kEyesAgent && eyesCallId[0]) { Agent::actionResult(eyesCallId, big, !ok); eyesCallId[0] = 0; }
          if (who == kEyesSerial) { Serial.println("--- eyes ---"); for (size_t i = 0, n = strlen(big); i < n; i += 64) { Serial.write((const uint8_t*)big + i, std::min<size_t>(64, n - i)); delay(4); } Serial.println("\n--- end ---"); }
        }
        if (!Agent::active()) eyesCallId[0] = 0;
        if (eyesPending[0] && Eyes::background() && Eyes::configured() && !Eyes::busy() && Net::online() && !Agent::active() && !Listen::isListening() &&
            Recorder::state() == Recorder::State::Idle && !Camera::isLive() && (lastBackground == 0 || millis() - lastBackground > 60000)) {
          // Already described (someone asked about it first): nothing to do.
          if (!Memory::seenFor(eyesPending, big, kBig) && eyesStart(eyesPending, "", kEyesBackground)) lastBackground = millis();
          eyesPending[0] = 0;
        } }
      // Scribe: each new recording is transcribed when Skylar is next online and not recording.
      { static Recorder::State recWas = Recorder::State::Idle;
        auto recNow = Recorder::state();
        if (recWas == Recorder::State::Recording && recNow != Recorder::State::Recording && Recorder::lastWav()[0]) strncpy(scribePending, Recorder::lastWav(), sizeof scribePending - 1);
        recWas = recNow;
        Scribe::update(now);
        if (recNow == Recorder::State::Recording) Scribe::cancel("a recording started");
        if (scribePending[0] && Scribe::automatic() && Scribe::configured() && Net::online() && !Scribe::busy() && recNow == Recorder::State::Idle && !Interview::active()) {
          Scribe::start(scribePending);       // an unusable file is not tried again
          scribePending[0] = 0;
        }
        bool sok; char spath[96];
        if (Scribe::poll(sok, spath, sizeof spath) && sok && shell.current() == &archiveScreen) archiveScreen.refresh(); }
      // Once connected, tell the agent what it remembers.
      static Agent::State before = Agent::State::Idle;
      auto cur = Agent::state();
      if (before == Agent::State::Connecting && cur != Agent::State::Idle && cur != Agent::State::Connecting && big && Memory::context(big, kBig)) Agent::context(big);
      before = cur; }
    if (agentMoveAt && (int32_t)(millis() - agentMoveAt) >= 0) { agentMoveAt = 0; if (agentMoveCmd >= 0) handleCommand(agentMoveCmd); agentMoveCmd = -1; }
    if (agentPowerOffAt && (int32_t)(millis() - agentPowerOffAt) >= 0) { agentPowerOffAt = 0; if (Agent::active()) Gimbal::setPowered(false); }
    if (agentAfterCmd != -2 && Agent::state() == Agent::State::Listening) { int cmd = agentAfterCmd; agentAfterCmd = -2; Agent::stop(""); if (cmd >= 0) handleCommand(cmd); }
    if (!Agent::active()) { agentAfterCmd = -2; agentMoveAt = agentPowerOffAt = 0; }
    auto as = Agent::state();
    // Once connected, tell the agent where it is: it cannot see its own body.
    if (was == Agent::State::Connecting && as != Agent::State::Idle && as != Agent::State::Connecting) {
      char t[700]; int k = snprintf(t, sizeof t, "Your robot body right now. "); bodyState(t + k, sizeof t - k); Agent::context(t);
    }
    if (as != was) {
      if (was != Agent::State::Idle && as == Agent::State::Idle && Agent::lastError()[0]) {
        if (Agent::connectedOnce()) sayAny({"We got cut off.", "Oh. The line dropped.", "Lost them. It is just me again."});
        else { LOGF("agent: no answer, listening locally"); openListening(); }      // never got through: fall back without a fuss
      }
      was = as;
    } }
  {
    Listen::update(now);
    static bool armed = false;
    if (Listen::cueDue()) { armed = true; faceScreen.setExpression(Expression::Alert, 600); LOGF("listen: speak now"); }
    if (!Listen::isListening()) armed = false;
    // The close-talk gate: a finger on the face, or someone within about 25 cm (leaves at 32 cm).
    // The measured distance is used as it is: the "furniture" rule and the lock are for attention, not for this.
    { static bool wasClose = false;
      bool close = Range::ok() ? (Range::mm() >= 0 && Range::mm() < (wasClose ? 320 : 250)) : (Proximity::ok() && Proximity::smoothed() - Proximity::base() >= (wasClose ? 10 : 16));
      wasClose = close;
      bool touch = M5.Touch.getCount() > 0 && shell.current() == &faceScreen;
      Agent::setGate(forcedGate >= 0 ? forcedGate == 1 : (touch || close)); }
    if (Agent::active()) faceScreen.setListening(Agent::waiting() ? 1 : (Agent::state() == Agent::State::Listening ? ((Agent::closeTalk() && !Agent::gateOpen()) ? 3 : 2) : 0), Agent::micLevel() * 8.0f);
    else faceScreen.setListening(Listen::isListening() ? (armed ? 2 : 1) : 0, Listen::level() * 8.0f);
    int cmd; auto ev = Listen::poll(cmd);
    if (ev == Listen::Event::Command) { Listen::stop(); handleCommand(cmd); }
    else if (ev == Listen::Event::Timeout) { Listen::stop(); LOGF("listen: timeout"); Personality::event(Personality::Event::NoCommand); }
    if (Listen::isListening() && now > listenUntil) {
      // The window is over: stop capturing, but let the recogniser finish what is buffered.
      static uint32_t drainUntil = 0;
      if (now <= listenUntil + 1) drainUntil = now + 6000;
      Listen::closeMic();
      if (Listen::isDrained() || now > drainUntil) { Listen::stop(); LOGF("listen: window expired"); Personality::event(Personality::Event::NoCommand); }
    }
  }
  faceScreen.setSpeaking(Agent::active() ? Agent::level() : Speech::isSpeaking() ? Speech::level() : (Recorder::state() == Recorder::State::Playing ? Recorder::level() : 0));
  profAdd(2, t0);

  // While listening, recognition needs nearly all of core 1: the UI loop steps
  // back (priority below the SR tasks, slow frames, longer sleeps) for the window.
  {
    static bool stepped = false;
    bool lst = Listen::isListening();
    if (lst != stepped) { stepped = lst; vTaskPrioritySet(nullptr, lst ? 4 : 6); }
    shell.setFrameInterval(lst ? 250 : 66);
  }

  // Personality: services holding the audio path or the camera count as busy.
  Personality::update(now, shell.current() == &faceScreen,
                      Listen::isListening() || Recorder::state() != Recorder::State::Idle || Camera::isLive() || Interview::active() || Agent::active(), Dance::active());
  t0 = micros(); shell.update(now); profAdd(3, t0);

  static uint32_t lastTick = 0;
  if (now - lastTick >= 60000) {
    lastTick = now;
    LOGF("tick: %s bat %d%% usb %d yaw %d pitch %d prox %d light %d", Personality::stateName(), M5.Power.getBatteryLevel(), (int)Personality::onUsbPower(), Gimbal::yaw(), Gimbal::pitch(), Proximity::raw(), Proximity::ambient());
  }

  serialConsole();

  profAdd(4, tLoop);
  profLoops++;
  if (now - profLast >= 5000) {
    profLast = now;
    if (profOn) {
      char line[200]; int n = snprintf(line, sizeof line, "prof %lu loops:", (unsigned long)profLoops);
      for (auto& p : prof) n += snprintf(line + n, sizeof line - n, " %s avg %lu max %lu |", p.name, (unsigned long)(p.totUs / (profLoops ? profLoops : 1)), (unsigned long)p.maxUs);
      Serial.println(line);
      Serial.printf("prof last screen draw %lu us, push %lu us\n", (unsigned long)Shell::lastDrawUs, (unsigned long)Shell::lastPushUs);
    }
    for (auto& p : prof) p.maxUs = p.totUs = 0;
    profLoops = 0;
  }
  delay(Listen::isListening() ? 10 : 3);
}
