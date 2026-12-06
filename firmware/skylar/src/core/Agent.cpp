#include "Agent.h"
#include <M5Unified.h>
#include <ArduinoJson.h>
#include <SD.h>
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_wifi.h"
#include <lwip/sockets.h>
#include "mbedtls/base64.h"
#include "freertos/idf_additions.h"
#include "Config.h"
#include "Log.h"
#include "Net.h"
#include "Gimbal.h"
#include "Listen.h"
#include "Speech.h"
#include "Recorder.h"
#include "Settings.h"
#include "VoiceCache.h"
#include "Mem.h"
#include "Memory.h"

namespace {
using Agent::State;
constexpr char kHost[] = "api.elevenlabs.io";
constexpr int kMicRate = 16000;
constexpr size_t kMicChunk = 1024;                // samples per uplink message (64 ms)
constexpr int kMicChunks = 48;                    // 3 s between the capture task and the network
constexpr size_t kDownSamples = 16000 * 30;       // agent speech buffered ahead of the speaker
constexpr size_t kMsgCap = 384 * 1024;            // largest server message accepted
constexpr size_t kPlayChunk = 2048;
constexpr uint32_t kTurnGapMs = 700;              // no agent audio for this long after playback = our turn
constexpr uint32_t kWindowIdleMs = 15000;         // attention-opened conversation: this long listening with nobody speaking closes it
constexpr float kSpeechLevel = 0.03f;             // microphone level that counts as someone speaking
constexpr uint32_t kQuietEndMs = 60000;           // nothing heard from either side: hang up
constexpr uint32_t kMaxMs = 10 * 60000;           // hard cap on one conversation

State st = State::Idle;
char err[72] = "";

// ---- shared between the main loop and the network task ----
volatile bool run = false;                        // main -> task: keep going
volatile bool taskAlive = false;
volatile bool connected = false;                  // task -> main: metadata received
volatile bool closed = false;                     // task -> main: the socket is gone
char closeWhy[72] = "";
volatile int outRate = 16000;                     // agent audio sample rate
volatile uint32_t lastAudioRx = 0;                // millis of the last agent audio message
volatile uint32_t lastHeard = 0;                  // millis of the last transcript or audio
volatile bool dropDown = false;                   // main -> task: discard agent audio until the next turn
volatile uint32_t rxMsgs = 0, txMsgs = 0, rxAudioBytes = 0;
volatile bool awaitingReply = false;               // the server has the user's turn; its reply has not arrived yet
volatile bool userSpoke = false;                   // task -> main: a transcript of the user arrived
bool windowMode = false;
uint32_t idleMs = 0, lastTick = 0, endedAt = 0;
volatile bool turnFinal = false;                   // task -> main: the server marked the end of the agent's reply
using ToolCall = Agent::Call;
struct ToolResult { char id[72]; char text[2400]; bool isError; };  // an empty id marks background context, not a result
QueueHandle_t qCall = nullptr, qResult = nullptr;
TaskHandle_t taskHandle = nullptr;
volatile bool speakingNow = false;                // main -> task: playback is running, keep the server from re-prompting

// microphone ring (capture task -> network task)
int16_t* micChunks[kMicChunks];
volatile int micHead = 0, micTail = 0;
volatile bool capRun = false;
TaskHandle_t capTask = nullptr;
volatile uint32_t micDropped = 0;
float micLvl = 0;
int16_t* replayPcm = nullptr;                     // bench: speech played into the uplink in place of the microphone
size_t replayLen = 0;
volatile int replaysLeft = 0;
bool traceOn = false;
volatile bool gateNow = false, gatedMode = false;   // close talk (see Agent.h)
volatile uint32_t gateClosedAt = 0; uint32_t gateSince = 0;
volatile bool ulawIn = false;                     // the agent takes ulaw_8000 from us (a quarter of the bytes of pcm_16000)
volatile int pingMax = 0, pingLast = 0;           // round trip the server measures, ms

uint8_t ulawOf(int s) {
  const int kBias = 0x84, kClip = 32635;
  int sign = 0; if (s < 0) { s = -s; sign = 0x80; }
  if (s > kClip) s = kClip;
  s += kBias;
  int exp = 7; for (int mask = 0x4000; !(s & mask) && exp > 0; mask >>= 1) --exp;
  return (uint8_t)~(sign | (exp << 4) | ((s >> (exp + 3)) & 0x0F));
}
volatile uint32_t tSendMax = 0, tReadMax = 0, tHandleMax = 0, tPollMax = 0, tGapMax = 0, tSendTotal = 0, loops = 0, sendSlow = 0;   // where the network task's time goes

// agent audio ring (network task -> main loop)
int16_t* down = nullptr;
volatile size_t dHead = 0, dTail = 0;
size_t dAvail() { return (dHead + kDownSamples - dTail) % kDownSamples; }
size_t dSpace() { return kDownSamples - 1 - dAvail(); }

char* msg = nullptr;                              // one server message, PSRAM
int16_t* playBuf[2] = {nullptr, nullptr};
int playIdx = 0;
bool spkOpen = false, micOpen = false;
float lvl = 0;
uint32_t startedAt = 0, speakSince = 0;
uint32_t internalAtStart = 0;

void fail(const char* why) { strncpy(closeWhy, why, sizeof closeWhy - 1); closed = true; }

// ---- microphone capture (same shape as the Recorder's) ----
void captureTask(void*) {
  int fill = 0, started = 0;
  M5.Mic.record(micChunks[0], kMicChunk, kMicRate, false);
  M5.Mic.record(micChunks[1], kMicChunk, kMicRate, false);
  while (capRun) {
    while (capRun && M5.Mic.isRecording() >= 2) vTaskDelay(1);
    if (!capRun) break;
    int next = (fill + 2) % kMicChunks;
    if (next == micTail) micDropped++;
    // The first moments after the microphone starts are a switch-on transient
    // that the server took for speech: those chunks go up as silence.
    if (started < 3) { ++started; memset(micChunks[fill], 0, kMicChunk * sizeof(int16_t)); }
    static size_t rpos = 0; static int chunkNo = 0; static bool playing = false;
    if (started == 3) { ++started; chunkNo = 0; playing = false; }
    if (replayPcm && replaysLeft > 0 && ++chunkNo == 24) { playing = true; rpos = 0; replaysLeft = replaysLeft - 1; }
    if (playing) {
      size_t k = std::min(kMicChunk, replayLen - rpos);
      memset(micChunks[fill], 0, kMicChunk * sizeof(int16_t));
      memcpy(micChunks[fill], replayPcm + rpos, k * sizeof(int16_t));
      rpos += k; if (rpos >= replayLen) playing = false;
    }
    // Close talk with the gate shut: the agent hears silence. A short tail after it shuts keeps the end of a word.
    if (gatedMode && !gateNow && millis() - gateClosedAt > 400) memset(micChunks[fill], 0, kMicChunk * sizeof(int16_t));
    int peak = 0;
    for (size_t i = 0; i < kMicChunk; i += 8) { int a = abs(micChunks[fill][i]); if (a > peak) peak = a; }
    micLvl = micLvl * 0.6f + (peak / 32768.0f) * 0.4f;
    micHead = (fill + 1) % kMicChunks;
    fill = (fill + 1) % kMicChunks;
    M5.Mic.record(micChunks[(fill + 1) % kMicChunks], kMicChunk, kMicRate, false);
  }
  while (M5.Mic.isRecording()) vTaskDelay(1);
  capTask = nullptr;
  vTaskDelete(nullptr);
}

void openMic() {
  if (micOpen) return;
  if (spkOpen) { M5.Speaker.end(); spkOpen = false; }
  M5.Mic.end();
  auto mc = M5.Mic.config(); mc.sample_rate = kMicRate; mc.stereo = false; mc.input_channel = m5::input_only_right;
  mc.magnification = Settings::micGain(); M5.Mic.config(mc);
  if (!M5.Mic.begin()) { fail("microphone would not start"); return; }
  micHead = micTail = 0; capRun = true; micLvl = 0;
  xTaskCreatePinnedToCore(captureTask, "agent-mic", 4096, nullptr, 10, &capTask, 0);
  micOpen = true;
}
void closeMic() {
  if (!micOpen) return;
  capRun = false;
  while (capTask) delay(2);
  M5.Mic.end();
  micOpen = false; micLvl = 0;
  micTail = micHead;                               // nothing half-said goes up later
}
void openSpeaker() {
  if (spkOpen) return;
  closeMic();
  M5.Speaker.begin();
  M5.Speaker.setVolume(Settings::volume());
  spkOpen = true;
}

// ---- network task ----
esp_transport_handle_t ws = nullptr, ssl = nullptr;

// The buffer must be writable: the WebSocket transport masks the payload in place.
bool sendText(char* s, int len) {
  uint32_t t0 = millis();
  int n = esp_transport_ws_send_raw(ws, (ws_transport_opcodes_t)(WS_TRANSPORT_OPCODES_TEXT | WS_TRANSPORT_OPCODES_FIN), s, len, 5000);
  uint32_t d = millis() - t0; tSendTotal = tSendTotal + d; if (d > tSendMax) tSendMax = d; if (d > 200) sendSlow = sendSlow + 1;
  if (n < 0) return false;
  txMsgs = txMsgs + 1;
  return true;
}

// Base64 text straight into the agent audio ring as 16-bit little-endian
// samples. Waits for room: TCP flow control then holds the server back.
void decodeAudio(const char* p, const char* end) {
  static int8_t tbl[256]; static bool ready = false;
  if (!ready) { memset(tbl, -1, sizeof tbl); const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; for (int i = 0; i < 64; ++i) tbl[(uint8_t)a[i]] = i; ready = true; }
  uint32_t acc = 0; int bits = 0; int lo = -1; uint32_t count = 0;
  for (; p < end && run; ++p) {
    int v = tbl[(uint8_t)*p];
    if (v < 0) continue;
    acc = (acc << 6) | v; bits += 6;
    if (bits < 8) continue;
    bits -= 8;
    uint8_t b = (acc >> bits) & 0xFF;
    if (lo < 0) { lo = b; continue; }
    int16_t s = (int16_t)(lo | (b << 8)); lo = -1;
    if (dropDown) continue;
    while (dSpace() == 0 && run && !dropDown) vTaskDelay(pdMS_TO_TICKS(20));
    down[dHead] = s; dHead = (dHead + 1) % kDownSamples; ++count;
  }
  rxAudioBytes = rxAudioBytes + count * 2;
}

int rateOf(const char* fmt) {
  if (!fmt || strncmp(fmt, "pcm_", 4)) return 0;
  return atoi(fmt + 4);
}

void handleMessage(char* m, int len) {
  rxMsgs = rxMsgs + 1;
  // Audio is by far the largest message: handled without a JSON parse.
  char* a = strstr(m, "\"audio_base_64\"");
  if (a) {
    char* q = strchr(a + 15, '"');
    if (!q) return;
    char* e = strchr(q + 1, '"');
    if (!e) e = m + len;
    lastAudioRx = lastHeard = millis(); awaitingReply = false;
    if (traceOn) LOGF("agent: rx audio (%d bytes)%s", len, dropDown ? ", discarded" : "");
    *a = 0;                                          // search the small parts either side of the audio text
    turnFinal = strstr(m, "\"is_final\":true") || strstr(e, "\"is_final\":true") || strstr(m, "\"is_final\": true") || strstr(e, "\"is_final\": true");
    decodeAudio(q + 1, e);
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, m, len)) { LOGF("agent: unparsed message (%d bytes)", len); return; }
  const char* type = doc["type"] | "";
  if (traceOn) LOGF("agent: rx %s (%d bytes)", type, len);
  if (!strcmp(type, "ping")) {
    char out[64]; int n = snprintf(out, sizeof out, "{\"type\":\"pong\",\"event_id\":%ld}", (long)(doc["ping_event"]["event_id"] | 0));
    sendText(out, n);
    int ms = doc["ping_event"]["ping_ms"] | 0; pingLast = ms; if (ms > pingMax) pingMax = ms;
  } else if (!strcmp(type, "conversation_initiation_metadata")) {
    JsonObject ev = doc["conversation_initiation_metadata_event"];
    const char* of = ev["agent_output_audio_format"] | "pcm_16000";
    const char* inf = ev["user_input_audio_format"] | "pcm_16000";
    LOGF("agent: connected, audio out %s in %s", of, inf);
    int r = rateOf(of);
    if (r < 8000 || r > 48000) { fail("agent voice format must be PCM"); return; }
    ulawIn = !strcmp(inf, "ulaw_8000");
    if (!ulawIn && rateOf(inf) != kMicRate) { fail("agent input format must be pcm_16000 or ulaw_8000"); return; }
    Memory::sessionId(ev["conversation_id"] | "");
    outRate = r; connected = true; lastHeard = millis();
  } else if (!strcmp(type, "user_transcript")) {
    lastHeard = millis();
    const char* said = doc["user_transcription_event"]["user_transcript"] | "";
    if (said[0] && strcmp(said, "...")) { userSpoke = true; awaitingReply = true; }
    LOGF("you: %s", said);
    Memory::line("you", said);
  } else if (!strcmp(type, "agent_response")) {
    lastHeard = millis();
    const char* reply = doc["agent_response_event"]["agent_response"] | "";
    LOGF("agent: %s", reply);
    Memory::line("skylar", reply);
  } else if (!strcmp(type, "agent_response_correction")) {
    Memory::line("skylar was interrupted, and of that had only said", doc["agent_response_correction_event"]["corrected_agent_response"] | "");
  } else if (!strcmp(type, "client_tool_call")) {
    JsonObject c = doc["client_tool_call"];
    static ToolCall& t = *(ToolCall*)heap_caps_malloc(sizeof(ToolCall), MALLOC_CAP_SPIRAM);
    memset(&t, 0, sizeof t);
    strncpy(t.id, c["tool_call_id"] | "", sizeof t.id - 1);
    strncpy(t.tool, c["tool_name"] | "", sizeof t.tool - 1);
    const char* act = c["parameters"]["action"] | "";
    strncpy(t.action, act[0] ? act : t.tool, sizeof t.action - 1);
    { const char* tx = c["parameters"]["text"] | ""; if (!tx[0]) tx = c["parameters"]["question"] | ""; strncpy(t.text, tx, sizeof t.text - 1); }
    t.days = c["parameters"]["days_ago"] | -1;
    LOGF("agent: asks for %s%s%.60s", t.action, t.text[0] ? ": " : "", t.text);
    { char did[80]; snprintf(did, sizeof did, "%s %.40s", t.action, t.text); Memory::line("skylar did", did); }
    if (xQueueSend(qCall, &t, 0) != pdTRUE) LOGF("agent: action queue full");
  } else if (!strcmp(type, "client_error")) {
    LOGF("agent: server error %d: %s", (int)(doc["error_event"]["code"] | 0), (const char*)(doc["error_event"]["message"] | ""));
  } else if (!strcmp(type, "interruption")) {
    LOGF("agent: interrupted by the server");
  } else if (!strcmp(type, "vad_score") || !strcmp(type, "internal_tentative_agent_response") || !strcmp(type, "agent_chat_response_part")) {
  } else {
    LOGF("agent: message type %s", type[0] ? type : "?");
  }
}

// Private agents need a signed URL, fetched with the API key. Returns the
// path and query to connect to, or "" on failure.
String signedPath() {
  String url = String("https://") + kHost + "/v1/convai/conversation/get-signed-url?agent_id=" + config.elevenAgentId;
  esp_http_client_config_t hc = {};
  hc.url = url.c_str(); hc.crt_bundle_attach = esp_crt_bundle_attach; hc.timeout_ms = 10000;
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  if (!h) return "";
  esp_http_client_set_header(h, "xi-api-key", config.elevenApiKey.c_str());
  String out;
  if (esp_http_client_open(h, 0) == ESP_OK) {
    esp_http_client_fetch_headers(h);
    int status = esp_http_client_get_status_code(h);
    char body[768]; int n = esp_http_client_read_response(h, body, sizeof body - 1);
    if (n < 0) n = 0;
    body[n] = 0;
    if (status == 200) {
      JsonDocument doc;
      if (!deserializeJson(doc, body)) {
        const char* u = doc["signed_url"] | "";
        const char* p = strstr(u, "/v1/");
        if (p) out = p;
      }
    } else LOGF("agent: signed URL refused, HTTP %d", status);
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  return out;
}

// The whole conversation. A function of its own so that everything it holds
// (the signed address is a heap string) is released when it returns: the task
// below never returns, it is suspended and deleted, and nothing on its stack
// would be destroyed.
void agentRun() {
  for (int i = 0; i < 60 && VoiceCache::fetching(); ++i) vTaskDelay(pdMS_TO_TICKS(50));   // one secure connection at a time
  String path;
  if (config.elevenApiKey.length()) path = signedPath();
  if (!path.length()) {
    if (config.elevenApiKey.length()) LOGF("agent: no signed URL, trying the public address");
    path = String("/v1/convai/conversation?agent_id=") + config.elevenAgentId;
  }
  LOGF("agent: internal RAM free %u KB before the socket", (unsigned)(Net::internalFreeNow() / 1024));
  if (run) {
    ssl = esp_transport_ssl_init();
    esp_transport_ssl_crt_bundle_attach(ssl, esp_crt_bundle_attach);
    ws = esp_transport_ws_init(ssl);
    esp_transport_ws_config_t wc = {};
    wc.ws_path = path.c_str(); wc.user_agent = "skylar"; wc.propagate_control_frames = true;   // handled below: left to the transport, a ping makes the next read wait out its timeout
    esp_transport_ws_set_config(ws, &wc);
    if (esp_transport_connect(ws, kHost, 443, 12000) < 0) {
      int code = esp_transport_ws_get_upgrade_request_status(ws);
      char w[72]; snprintf(w, sizeof w, "could not connect (HTTP %d)", code);
      fail(w);
    } else {
      // Each message is two writes (header, payload): without this the second can wait for the first to be acknowledged.
      { int fd = esp_transport_get_socket(ws); int one = 1; if (fd >= 0) setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); }
      LOGF("agent: socket open, internal RAM free %u KB, TLS in PSRAM %u KB", (unsigned)(Net::internalFreeNow() / 1024), (unsigned)(Mem::tlsInPsram() / 1024));
      char hello[] = "{\"type\":\"conversation_initiation_client_data\"}";   // on the stack: the transport masks the payload in place
      if (!sendText(hello, sizeof hello - 1)) fail("could not send");
    }
  }
  static char* up = nullptr; constexpr size_t kUp = 8192;
  if (!up) up = (char*)heap_caps_malloc(kUp, MALLOC_CAP_SPIRAM);
  int msgLen = 0; bool inMsg = false;
  uint32_t lastTop = millis();
  while (run && !closed) {
    { uint32_t t = millis(); if (t - lastTop > tGapMax) tGapMax = t - lastTop; lastTop = t; loops = loops + 1; }
    // Uplink: every finished microphone chunk goes up as one message.
    while (micTail != micHead && run && !closed) {
      int n = snprintf(up, kUp, "{\"user_audio_chunk\":\"");
      size_t olen = 0;
      if (ulawIn) {
        // 16 kHz to 8 kHz with a short low-pass (1 2 1), then mu-law: one byte per 8 kHz sample.
        static uint8_t u[kMicChunk / 2]; static int prev = 0;
        const int16_t* x = micChunks[micTail];
        for (size_t i = 0; i < kMicChunk / 2; ++i) { int a = x[2 * i], b = x[2 * i + 1]; u[i] = ulawOf((prev + 2 * a + b) / 4); prev = b; }
        mbedtls_base64_encode((unsigned char*)up + n, kUp - n - 4, &olen, u, sizeof u);
      } else
      mbedtls_base64_encode((unsigned char*)up + n, kUp - n - 4, &olen, (const unsigned char*)micChunks[micTail], kMicChunk * 2);
      n += olen; up[n++] = '"'; up[n++] = '}';
      micTail = (micTail + 1) % kMicChunks;
      if (!sendText(up, n)) { fail("connection lost while sending"); break; }
    }
    if (closed) break;
    { static ToolResult& r = *(ToolResult*)heap_caps_malloc(sizeof(ToolResult), MALLOC_CAP_SPIRAM);
      while (xQueueReceive(qResult, &r, 0) == pdTRUE) {
        JsonDocument d;
        if (r.id[0]) { d["type"] = "client_tool_result"; d["tool_call_id"] = r.id; d["result"] = r.text; d["is_error"] = r.isError; }
        else { d["type"] = "contextual_update"; d["text"] = r.text; }
        int n = serializeJson(d, up, kUp);
        if (!sendText(up, n)) { fail("connection lost while sending"); break; }
      } }
    if (closed) break;
    // The server sends speech faster than it plays. While Skylar is still
    // playing it, tell the server the user is there so it does not re-prompt.
    static uint32_t lastActivity = 0;
    if (speakingNow && millis() - lastActivity > 2000) {
      lastActivity = millis();
      char act[] = "{\"type\":\"user_activity\"}";
      if (!sendText(act, sizeof act - 1)) { fail("connection lost while sending"); break; }
    }
    // Downlink: gather one whole message (it may span frames), then act on it.
    uint32_t tp = millis();
    int pr = esp_transport_poll_read(ws, 15);
    { uint32_t d = millis() - tp; if (d > tPollMax) tPollMax = d; }
    if (pr < 0) { fail("connection lost"); break; }
    if (pr == 0) continue;
    uint32_t tr = millis();
    int n = esp_transport_read(ws, msg + msgLen, kMsgCap - 1 - msgLen, 2000);
    { uint32_t d = millis() - tr; if (d > tReadMax) tReadMax = d; }
    if (n < 0) { char w[72]; snprintf(w, sizeof w, "connection closed by the server (read %d, errno %d)", n, errno); fail(w); break; }
    auto op = esp_transport_ws_get_read_opcode(ws);
    if (op == WS_TRANSPORT_OPCODES_CLOSE) { fail("the agent ended the conversation"); break; }
    if (op == WS_TRANSPORT_OPCODES_PING) { esp_transport_ws_send_raw(ws, (ws_transport_opcodes_t)(WS_TRANSPORT_OPCODES_PONG | WS_TRANSPORT_OPCODES_FIN), msg + msgLen, n, 1000); continue; }
    if (op == WS_TRANSPORT_OPCODES_PONG) continue;
    int want = esp_transport_ws_get_read_payload_len(ws);
    int got = n;
    while (got < want && run) {
      if (msgLen + got >= (int)kMsgCap - 1) { fail("message too large"); break; }
      int k = esp_transport_read(ws, msg + msgLen + got, kMsgCap - 1 - msgLen - got, 5000);
      if (k <= 0) { fail("connection lost mid-message"); break; }
      got += k;
    }
    if (closed) break;
    msgLen += got; inMsg = true;
    if (!esp_transport_ws_get_fin_flag(ws)) continue;      // more frames of this message to come
    if (inMsg && msgLen > 0) { msg[msgLen] = 0; uint32_t th = millis(); handleMessage(msg, msgLen); uint32_t d = millis() - th; if (d > tHandleMax) tHandleMax = d; }
    msgLen = 0; inMsg = false;
  }
  // Destroying the WebSocket layer does not destroy the TLS layer under it.
  if (ws) { esp_transport_close(ws); esp_transport_destroy(ws); ws = nullptr; }
  if (ssl) { esp_transport_destroy(ssl); ssl = nullptr; }
  if (!closed) fail("");
}

void agentTask(void*) {
  agentRun();
  taskAlive = false;
  vTaskSuspend(nullptr);                           // its stack is in PSRAM: the main loop deletes it
}

void reapTask() { if (taskHandle && !taskAlive) { vTaskDeleteWithCaps(taskHandle); taskHandle = nullptr; } }

void set(State s) { st = s; speakingNow = (s == State::Speaking); }
}  // namespace

bool Agent::configured() { return config.elevenAgentId.length() > 0; }
bool Agent::active() { return st != State::Idle; }
State Agent::state() { return st; }
const char* Agent::stateName() {
  switch (st) { case State::Connecting: return "connecting"; case State::Listening: return "listening"; case State::Speaking: return "speaking"; default: return "idle"; }
}
float Agent::level() { return lvl; }
float Agent::micLevel() { return micLvl; }
const char* Agent::lastError() { return err; }

bool Agent::waiting() { return st == State::Connecting || (st == State::Listening && awaitingReply); }
bool Agent::connectedOnce() { return connected; }
uint32_t Agent::endedMs() { return endedAt; }

bool Agent::start(bool window) {
  if (st != State::Idle || taskAlive) return false;
  reapTask();
  if (!qCall) { qCall = xQueueCreateWithCaps(4, sizeof(ToolCall), MALLOC_CAP_SPIRAM); qResult = xQueueCreateWithCaps(4, sizeof(ToolResult), MALLOC_CAP_SPIRAM); }
  xQueueReset(qCall); xQueueReset(qResult);
  err[0] = 0;
  if (!configured()) { strcpy(err, "no agent id in skylar.json"); LOGF("agent: %s", err); return false; }
  if (!Net::online()) { strcpy(err, "not online"); LOGF("agent: %s", err); return false; }
  if (Recorder::state() != Recorder::State::Idle) { strcpy(err, "audio is busy"); LOGF("agent: %s", err); return false; }
  // The speech ring and message buffer (1.3 MB of PSRAM) are held only for the conversation.
  if (!down) down = (int16_t*)heap_caps_malloc(kDownSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  if (!msg) msg = (char*)heap_caps_malloc(kMsgCap, MALLOC_CAP_SPIRAM);
  if (!playBuf[0]) {
    for (auto& c : micChunks) c = (int16_t*)heap_caps_malloc(kMicChunk * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    for (auto& b : playBuf) b = (int16_t*)heap_caps_malloc(kPlayChunk * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  }
  if (!down || !msg || !playBuf[1]) { strcpy(err, "out of memory"); LOGF("agent: %s", err); return false; }
  VoiceCache::setAllowed(false);
  Listen::stop();
  Speech::stop();
  Gimbal::setPowered(false);                       // servo supply chirps into the mics
  dHead = dTail = 0; micHead = micTail = 0; dropDown = false;
  connected = closed = false; closeWhy[0] = 0; rxMsgs = txMsgs = rxAudioBytes = 0; micDropped = 0;
  startedAt = millis(); lastAudioRx = lastHeard = startedAt; lvl = 0;
  windowMode = window; idleMs = 0; lastTick = startedAt; userSpoke = false; awaitingReply = false;
  internalAtStart = Net::internalFreeNow();
  tSendMax = tReadMax = tHandleMax = tPollMax = tGapMax = tSendTotal = loops = sendSlow = 0; pingMax = 0;
  Memory::sessionBegin();
  gatedMode = false;
  // The radio's power saving sleeps between the access point's beacons. In about one
  // conversation in five that held every acknowledgement back: each microphone message
  // took 400 ms to send in place of 5, the server got a third of the audio and nothing
  // came back. Awake for the conversation, power saving again afterwards.
  esp_wifi_set_ps(WIFI_PS_NONE);
  run = true; taskAlive = true;
  // The stack lives in PSRAM: internal RAM is what runs out during a conversation.
  // That is safe only because this task never writes to flash (log lines are queued).
  turnFinal = false;
  // Priority 1, below M5Unified's speaker task (2): at 3, decoding a burst of
  // incoming speech starved playback and put clicks in the agent's voice.
  if (xTaskCreatePinnedToCoreWithCaps(agentTask, "agent", 12288, nullptr, 1, &taskHandle, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
    run = false; taskAlive = false; Gimbal::setPowered(true);
    strcpy(err, "no memory for the task"); LOGF("agent: %s", err); return false;
  }
  set(State::Connecting);
  LOGF("agent: connecting");
  return true;
}

void Agent::stop(const char* why) {
  if (st == State::Idle) return;
  run = false;
  closeMic();
  if (spkOpen) M5.Speaker.stop();
  uint32_t t0 = millis();
  while (taskAlive && millis() - t0 < 8000) delay(10);
  reapTask();
  if (!taskAlive) { heap_caps_free(down); heap_caps_free(msg); down = nullptr; msg = nullptr; }   // the task is gone: nothing else touches them
  M5.Mic.end();
  M5.Speaker.begin();                              // the rest of Skylar expects the speaker ready
  M5.Speaker.setVolume(Settings::volume());
  spkOpen = false;
  Gimbal::setPowered(true);
  endedAt = millis();
  Memory::sessionEnd((millis() - startedAt) / 1000);
  esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
  if (replayPcm && !taskAlive && !capTask) { replaysLeft = 0; heap_caps_free(replayPcm); replayPcm = nullptr; }   // a bench clip is for one conversation
  strncpy(err, why ? why : "", sizeof err - 1); err[sizeof err - 1] = 0;
  LOGF("agent: ended%s%s after %lu s", err[0] ? ": " : "", err, (unsigned long)((millis() - startedAt) / 1000));
  LOGF("agent: %lu msgs in, %lu out, %lu KB speech, %lu mic drops, RAM min %u KB", (unsigned long)rxMsgs, (unsigned long)txMsgs,
       (unsigned long)(rxAudioBytes / 1024), (unsigned long)micDropped, (unsigned)(Net::internalMinEver() / 1024));
  LOGF("agent: ping %d ms, gap %lu, send max %lu total %lu slow %lu, poll %lu read %lu handle %lu, rssi %d",
       (int)pingMax, (unsigned long)tGapMax, (unsigned long)tSendMax, (unsigned long)tSendTotal, (unsigned long)sendSlow,
       (unsigned long)tPollMax, (unsigned long)tReadMax, (unsigned long)tHandleMax, Net::rssi());
  set(State::Idle); lvl = 0;
}

void Agent::interrupt() {
  if (st != State::Speaking) return;
  LOGF("agent: interrupted by a tap");
  dropDown = true;                                 // discard the rest of this reply as it arrives
  dTail = dHead;
  M5.Speaker.stop();
  lastAudioRx = millis() - kTurnGapMs + 250;       // listen again a quarter of a second from now
}

void Agent::update(uint32_t) {
  if (st == State::Idle) return;
  // The loop's own timestamp can be older than a start made earlier in the
  // same pass, which made "now - startedAt" wrap and end the conversation at once.
  const uint32_t now = millis();
  if (closed) { stop(closeWhy); return; }
  if (now - startedAt > kMaxMs) { stop("ten minute limit"); return; }
  if (st == State::Connecting) {
    if (connected) { set(State::Speaking); speakSince = now; lastAudioRx = now + 800; }   // give the greeting time to arrive
    else if (now - startedAt > 20000) stop("timed out connecting");
    return;
  }
  if (now - lastHeard > kQuietEndMs && (int32_t)(now - lastHeard) > 0) { stop("nobody spoke for a minute"); return; }

  // A conversation opened by attention is a listening window, like the local
  // one: it closes itself once nobody has spoken for a while. Time spent
  // listening counts; time the agent spends talking does not.
  uint32_t dt = now - lastTick; lastTick = now;
  if (userSpoke || (st == State::Listening && micLvl > kSpeechLevel)) { userSpoke = false; idleMs = 0; }
  else if (st == State::Listening) idleMs += dt;
  if (windowMode && idleMs > kWindowIdleMs) { stop(""); return; }

  if (st == State::Listening && !gatedMode && gateNow && now - gateSince >= 1000) {
    gatedMode = true;
    LOGF("agent: close talk from here: listening only while someone is close or touching the face");
  }
  size_t avail = dAvail();
  if (st == State::Listening) {
    if (avail > 0) { set(State::Speaking); speakSince = now; }
    else return;
  }
  // Speaking: start once a little is buffered, keep two chunks queued.
  if (!spkOpen) {
    if (avail >= (size_t)outRate * 2 / 5 || (avail > 0 && now - lastAudioRx > 200 && (int32_t)(now - lastAudioRx) > 0)) openSpeaker();
  }
  if (spkOpen) {
    M5.Speaker.setVolume(Settings::volume());      // "speak up" takes effect mid-reply
    while (avail > 0 && M5.Speaker.isPlaying(0) < 2) {
      size_t n = std::min(avail, kPlayChunk);
      int16_t* b = playBuf[playIdx];
      int peak = 0;
      for (size_t i = 0; i < n; ++i) { b[i] = down[dTail]; dTail = (dTail + 1) % kDownSamples; int a = abs(b[i]); if (a > peak) peak = a; }
      lvl = lvl * 0.6f + (peak / 32768.0f) * 0.4f;
      M5.Speaker.playRaw(b, n, outRate, false, 1, 0);
      playIdx ^= 1;
      avail = dAvail();
    }
  }
  bool silent = avail == 0 && (!spkOpen || !M5.Speaker.isPlaying(0));
  if (silent) lvl = 0;
  // Our turn: at once when the server marked the reply finished, else after a gap with no more audio.
  if (silent && (int32_t)(now - lastAudioRx) > (int32_t)(turnFinal ? 120 : kTurnGapMs)) {
    dropDown = false; turnFinal = false;
    openMic();
    if (micOpen) { set(State::Listening); lastHeard = now; }
  }
}

bool Agent::pollCall(Call& c) { return qCall && st != State::Idle && xQueueReceive(qCall, &c, 0) == pdTRUE; }

void Agent::actionResult(const char* id, const char* text, bool isError) {
  if (!qResult || st == State::Idle) return;
  static ToolResult& r = *(ToolResult*)heap_caps_malloc(sizeof(ToolResult), MALLOC_CAP_SPIRAM);   // main loop only; too large for its stack
  memset(&r, 0, sizeof r);
  strncpy(r.id, id, sizeof r.id - 1); strncpy(r.text, text, sizeof r.text - 1); r.isError = isError;
  xQueueSend(qResult, &r, 0);
}
void Agent::context(const char* text) {
  if (!qResult || st == State::Idle) return;
  static ToolResult& r = *(ToolResult*)heap_caps_malloc(sizeof(ToolResult), MALLOC_CAP_SPIRAM);
  memset(&r, 0, sizeof r);
  strncpy(r.text, text, sizeof r.text - 1);
  xQueueSend(qResult, &r, 0);
}
void Agent::setTrace(bool on) { traceOn = on; }
void Agent::setReplay(const char* path, int times) {
  replaysLeft = 0;
  if (!path || !path[0]) { LOGF("agent: replay off"); return; }
  File f = SD.open(path, FILE_READ);
  if (!f || f.size() < 1000) { LOGF("agent: no replay file %s", path); return; }
  size_t bytes = std::min<size_t>(f.size() - 44, 16000 * 2 * 12);
  if (replayPcm) { heap_caps_free(replayPcm); replayPcm = nullptr; }
  replayPcm = (int16_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
  if (!replayPcm) { f.close(); return; }
  f.seek(44);
  replayLen = f.read((uint8_t*)replayPcm, bytes) / 2;
  f.close();
  replaysLeft = times;
  LOGF("agent: next conversation hears %s (%.1f s) in place of the room", path, replayLen / 16000.0f);
}

void Agent::setGate(bool open) {
  if (open && !gateNow) gateSince = millis();
  if (!open && gateNow) gateClosedAt = millis();
  gateNow = open;
}
bool Agent::closeTalk() { return st != State::Idle && gatedMode; }
bool Agent::gateOpen() { return gateNow; }
