#include "Eyes.h"
#include <SD.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <lwip/sockets.h>
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "freertos/idf_additions.h"
#include "Config.h"
#include "Log.h"
#include "Net.h"

namespace {
constexpr char kHost[] = "api.elevenlabs.io";
constexpr size_t kJpegCap = 200 * 1024;
constexpr size_t kMsgCap = 16 * 1024;
constexpr size_t kTextCap = 900;
constexpr char kBoundary[] = "skylarEyesBoundary7d3f";

Preferences prefs;
char agentId[48] = "";
bool bgOn = true;

// one request at a time: the main loop fills these, the task works on them
enum : uint8_t { Idle, Requested, Working, Done };
volatile uint8_t state = Idle;
uint8_t* jpeg = nullptr; size_t jpegLen = 0;
char* msg = nullptr;
char question[240] = "", photoPath[96] = "";
char* answer = nullptr; volatile bool answerOk = false;
int jobTag = 0;
uint32_t startedAt = 0, lastMs = 0, okCount = 0, failCount = 0;

void fail(const char* why) { strncpy(answer, why, kTextCap - 1); answer[kTextCap - 1] = 0; answerOk = false; }

String signedPath() {
  String url = String("https://") + kHost + "/v1/convai/conversation/get-signed-url?agent_id=" + agentId;
  esp_http_client_config_t hc = {};
  hc.url = url.c_str(); hc.crt_bundle_attach = esp_crt_bundle_attach; hc.timeout_ms = 10000;
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  String out;
  if (!h) return out;
  esp_http_client_set_header(h, "xi-api-key", config.elevenApiKey.c_str());
  if (esp_http_client_open(h, 0) == ESP_OK) {
    esp_http_client_fetch_headers(h);
    int status = esp_http_client_get_status_code(h);
    char body[768]; int n = esp_http_client_read_response(h, body, sizeof body - 1);
    if (n < 0) n = 0;
    body[n] = 0;
    JsonDocument doc;
    if (status == 200 && !deserializeJson(doc, body)) { const char* p = strstr(doc["signed_url"] | "", "/v1/"); if (p) out = p; }
    else LOGF("eyes: signed address refused, HTTP %d", status);
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  return out;
}

bool wsSend(esp_transport_handle_t ws, char* s, int len) {      // s must be writable: the payload is masked in place
  return esp_transport_ws_send_raw(ws, (ws_transport_opcodes_t)(WS_TRANSPORT_OPCODES_TEXT | WS_TRANSPORT_OPCODES_FIN), s, len, 5000) >= 0;
}

// One whole text message into msg. Length, 0 on time-out, -1 when the socket is gone.
int wsRecv(esp_transport_handle_t ws, int timeoutMs) {
  uint32_t t0 = millis(); int len = 0;
  while ((int)(millis() - t0) < timeoutMs) {
    int pr = esp_transport_poll_read(ws, 50);
    if (pr < 0) return -1;
    if (pr == 0) continue;
    int n = esp_transport_read(ws, msg + len, kMsgCap - 1 - len, 2000);
    if (n < 0) return -1;
    auto op = esp_transport_ws_get_read_opcode(ws);
    if (op == WS_TRANSPORT_OPCODES_CLOSE) return -1;
    if (op == WS_TRANSPORT_OPCODES_PING) { esp_transport_ws_send_raw(ws, (ws_transport_opcodes_t)(WS_TRANSPORT_OPCODES_PONG | WS_TRANSPORT_OPCODES_FIN), msg + len, n, 1000); continue; }
    if (op == WS_TRANSPORT_OPCODES_PONG) continue;
    int want = esp_transport_ws_get_read_payload_len(ws), got = n;
    while (got < want) {
      if (len + got >= (int)kMsgCap - 1) return -1;
      int k = esp_transport_read(ws, msg + len + got, kMsgCap - 1 - len - got, 5000);
      if (k <= 0) return -1;
      got += k;
    }
    len += got;
    if (!esp_transport_ws_get_fin_flag(ws)) continue;
    msg[len] = 0;
    return len;
  }
  return 0;
}

// The JPEG as a multipart upload to the conversation. Returns the file id, "" on failure.
String upload(const char* conversationId) {
  String url = String("https://") + kHost + "/v1/convai/conversations/" + conversationId + "/files";
  char head[200]; int hl = snprintf(head, sizeof head, "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"photo.jpg\"\r\nContent-Type: image/jpeg\r\n\r\n", kBoundary);
  char tail[48]; int tl = snprintf(tail, sizeof tail, "\r\n--%s--\r\n", kBoundary);
  char ctype[80]; snprintf(ctype, sizeof ctype, "multipart/form-data; boundary=%s", kBoundary);
  esp_http_client_config_t hc = {};
  hc.url = url.c_str(); hc.crt_bundle_attach = esp_crt_bundle_attach; hc.timeout_ms = 8000; hc.method = HTTP_METHOD_POST;
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  String id;
  if (!h) return id;
  esp_http_client_set_header(h, "xi-api-key", config.elevenApiKey.c_str());
  esp_http_client_set_header(h, "Content-Type", ctype);
  auto writeAll = [&](const char* p, int n) { while (n > 0) { int w = esp_http_client_write(h, p, std::min(n, 4096)); if (w <= 0) return false; p += w; n -= w; } return true; };
  uint32_t t0 = millis();
  if (esp_http_client_open(h, hl + (int)jpegLen + tl) != ESP_OK) LOGF("eyes: upload could not connect (%lu ms)", (unsigned long)(millis() - t0));
  else {
    uint32_t t1 = millis();
    if (!(writeAll(head, hl) && writeAll((const char*)jpeg, (int)jpegLen) && writeAll(tail, tl))) LOGF("eyes: upload stalled while sending (connect %lu ms, send %lu ms)", (unsigned long)(t1 - t0), (unsigned long)(millis() - t1));
    else {
      uint32_t t2 = millis();
      int64_t hdr = esp_http_client_fetch_headers(h);
      if (hdr < 0) LOGF("eyes: no reply to the upload (connect %lu, send %lu, wait %lu ms)", (unsigned long)(t1 - t0), (unsigned long)(t2 - t1), (unsigned long)(millis() - t2));
      int status = esp_http_client_get_status_code(h);
      char body[400]; int n = esp_http_client_read_response(h, body, sizeof body - 1);
      if (n < 0) n = 0;
      body[n] = 0;
      JsonDocument doc;
      if (status == 200 && !deserializeJson(doc, body)) id = (const char*)(doc["file_id"] | "");
      else { for (char* c = body; *c; ++c) if ((uint8_t)*c < 32) *c = ' '; LOGF("eyes: upload refused, HTTP %d %.70s", status, body); }
    }
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  return id;
}

// Everything the request holds is released when this returns (the task itself never does).
void run() {
  String path = signedPath();
  if (!path.length()) { fail("could not reach the eyes agent"); return; }
  esp_transport_handle_t ssl = esp_transport_ssl_init();
  esp_transport_ssl_crt_bundle_attach(ssl, esp_crt_bundle_attach);
  esp_transport_handle_t ws = esp_transport_ws_init(ssl);
  esp_transport_ws_config_t wc = {};
  wc.ws_path = path.c_str(); wc.user_agent = "skylar"; wc.propagate_control_frames = true;
  esp_transport_ws_set_config(ws, &wc);
  bool got = false;
  if (esp_transport_connect(ws, kHost, 443, 12000) < 0) fail("could not connect to the eyes agent");
  else {
    { int fd = esp_transport_get_socket(ws); int one = 1; if (fd >= 0) setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); }
    char hello[] = "{\"type\":\"conversation_initiation_client_data\"}";
    wsSend(ws, hello, sizeof hello - 1);
    String conv, fileId; bool asked = false;
    uint32_t t0 = millis();
    while (millis() - t0 < 30000 && !got) {
      int n = wsRecv(ws, 1000);
      if (n < 0) { fail("the eyes agent hung up"); break; }
      if (n == 0) continue;
      JsonDocument doc;
      if (deserializeJson(doc, msg, n)) continue;
      const char* type = doc["type"] | "";
      if (!strcmp(type, "ping")) {
        char out[64]; int k = snprintf(out, sizeof out, "{\"type\":\"pong\",\"event_id\":%ld}", (long)(doc["ping_event"]["event_id"] | 0));
        wsSend(ws, out, k);
      } else if (!strcmp(type, "conversation_initiation_metadata") && !asked) {
        conv = (const char*)(doc["conversation_initiation_metadata_event"]["conversation_id"] | "");
        fileId = upload(conv.c_str());
        if (!fileId.length()) fileId = upload(conv.c_str());            // about one upload in six gets no reply: once more
        if (!fileId.length()) { fail("the photo could not be sent"); break; }
        JsonDocument q;
        q["type"] = "multimodal_message";
        q["text"]["type"] = "user_message";
        q["text"]["text"] = question[0] ? question : "What do you see?";
        JsonObject f = q["files"].add<JsonObject>(); f["type"] = "file_input"; f["file_id"] = fileId;
        int k = serializeJson(q, msg, kMsgCap);
        if (!wsSend(ws, msg, k)) { fail("the question could not be sent"); break; }
        asked = true;
      } else if (!strcmp(type, "agent_response") && asked) {
        const char* text = doc["agent_response_event"]["agent_response"] | "";
        if (text[0]) { strncpy(answer, text, kTextCap - 1); answer[kTextCap - 1] = 0; for (char* c = answer; *c; ++c) if ((uint8_t)*c < 32) *c = ' '; answerOk = true; got = true; }
      } else if (!strcmp(type, "client_error")) {
        LOGF("eyes: server error %s", (const char*)(doc["error_event"]["message"] | ""));
      }
    }
    if (!got && answer[0] == 0) fail("no description came back in time");
  }
  esp_transport_close(ws); esp_transport_destroy(ws); esp_transport_destroy(ssl);
}

void task(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(100));
    if (state != Requested) continue;
    state = Working;
    answer[0] = 0; answerOk = false;
    run();
    state = Done;
  }
}
}  // namespace

void Eyes::begin() {
  prefs.begin("skylar", false);
  prefs.getString("eyesAgent", agentId, sizeof agentId);
  bgOn = prefs.getBool("eyesBg", true);
  answer = (char*)heap_caps_calloc(1, kTextCap, MALLOC_CAP_SPIRAM);
  msg = (char*)heap_caps_malloc(kMsgCap, MALLOC_CAP_SPIRAM);
  if (!answer || !msg) return;
  // PSRAM stack, like the other network tasks: it never touches the card or flash.
  xTaskCreatePinnedToCoreWithCaps(task, "eyes", 12288, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM);
  LOGF("eyes: %s", statusText());
}

bool Eyes::configured() { return agentId[0] && config.elevenApiKey.length() > 0; }
bool Eyes::busy() { return state != Idle; }
bool Eyes::background() { return bgOn; }
void Eyes::setBackground(bool on) { if (on != bgOn) { bgOn = on; prefs.putBool("eyesBg", on); } LOGF("eyes: look-around photos %s described in the background", on ? "are" : "are not"); }
void Eyes::setAgentId(const char* id) {
  strncpy(agentId, id ? id : "", sizeof agentId - 1); agentId[sizeof agentId - 1] = 0;
  prefs.putString("eyesAgent", agentId);
  LOGF("eyes: agent %s", agentId[0] ? "set" : "forgotten");
}
const char* Eyes::statusText() {
  static char s[96];
  snprintf(s, sizeof s, "%s, background %s, %lu described, %lu failed, last took %lu ms", configured() ? "agent set" : "no agent set (E:id:<id>)",
           bgOn ? "on" : "off", (unsigned long)okCount, (unsigned long)failCount, (unsigned long)lastMs);
  return s;
}

bool Eyes::describe(const char* jpgPath, const char* q, int tag) {
  if (state != Idle || !configured() || !Net::online() || !answer || !msg) return false;
  File f = SD.open(jpgPath, FILE_READ);
  if (!f) { LOGF("eyes: no photo at %s", jpgPath); return false; }
  size_t n = f.size();
  if (n < 500 || n > kJpegCap) { f.close(); LOGF("eyes: photo is %u bytes, not sent", (unsigned)n); return false; }
  jpeg = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);          // held only for this request: PSRAM is short during a conversation
  if (!jpeg) { f.close(); return false; }
  jpegLen = f.read(jpeg, n);
  f.close();
  if (jpegLen != n) { heap_caps_free(jpeg); jpeg = nullptr; return false; }
  strncpy(question, q ? q : "", sizeof question - 1); question[sizeof question - 1] = 0;
  strncpy(photoPath, jpgPath, sizeof photoPath - 1); photoPath[sizeof photoPath - 1] = 0;
  jobTag = tag; startedAt = millis();
  state = Requested;
  LOGF("eyes: looking at %s (%u KB)%s%.50s", jpgPath, (unsigned)(n / 1024), question[0] ? ", asked: " : "", question);
  return true;
}

bool Eyes::poll(int& tag, bool& ok, char* text, size_t n, char* path, size_t pathLen) {
  if (state != Done) return false;
  tag = jobTag; ok = answerOk;
  strncpy(text, answer, n - 1); text[n - 1] = 0;
  strncpy(path, photoPath, pathLen - 1); path[pathLen - 1] = 0;
  lastMs = millis() - startedAt;
  if (ok) ++okCount; else ++failCount;
  heap_caps_free(jpeg); jpeg = nullptr;
  LOGF("eyes: %s in %lu ms: %.60s", ok ? "described" : "failed", (unsigned long)lastMs, text);
  state = Idle;
  return true;
}

void Eyes::update(uint32_t) {}
