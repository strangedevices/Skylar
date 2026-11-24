// Skylar bench: can the CoreS3 run useful vision models locally?
// Models are ESP-DL (Espressif, MIT), run through the esp-dl library that ships
// inside the Arduino core. The detector constructors follow Espressif's model
// components (human_face_detect, pedestrian_detect, hand_detect) at v3.3.11.
//
// Serial: 0 camera only | 1 face (MSR+MNP, 2 stage) | 2 pedestrian | 3 face (ESPDet 224)
//         4 hand (ESPDet 224) | a  automatic run of every mode, 8 s each, with a summary
//         d display on/off (to see what the preview costs) | s status now
#include <M5Unified.h>
#include <esp_camera.h>
#include <list>
#include "dl_model_base.hpp"
#include "dl_detect_base.hpp"
#include "dl_detect_msr_postprocessor.hpp"
#include "dl_detect_mnp_postprocessor.hpp"
#include "dl_detect_pico_postprocessor.hpp"
#include "dl_detect_espdet_postprocessor.hpp"

#define EMBED(sym, file) \
  extern const uint8_t sym##_start[] asm("_binary_" file "_espdl_start"); \
  extern const uint8_t sym##_end[] asm("_binary_" file "_espdl_end");
EMBED(msr, "human_face_detect_msr_s8_v1")
EMBED(mnp, "human_face_detect_mnp_s8_v1")
EMBED(espface, "espdet_pico_224_224_face")
EMBED(ped, "pedestrian_detect_pico_s8_v1")
EMBED(hand, "espdet_pico_224_224_hand")

// ---------- memory bookkeeping ----------
static size_t freePsram() { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }
static size_t freeInternal() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }

// A 16-byte aligned RAM copy of an embedded model. (A real integration would
// use an aligned flash section or a partition and spend no RAM on this; the
// copy keeps the bench simple and its size is reported separately.)
struct Blob { uint8_t* p = nullptr; size_t n = 0; };
static Blob loadBlob(const uint8_t* start, const uint8_t* end) {
  Blob b; b.n = end - start;
  b.p = (uint8_t*)heap_caps_aligned_alloc(16, b.n, MALLOC_CAP_SPIRAM);
  if (b.p) memcpy(b.p, start, b.n);
  return b;
}

static dl::Model* makeModel(const Blob& b) {
  auto* m = new dl::Model((const char*)b.p, fbs::MODEL_LOCATION_IN_FLASH_RODATA, 0, dl::MEMORY_MANAGER_GREEDY, nullptr, false);
  m->minimize();
  return m;
}

// ---------- detectors (constructor parameters from Espressif's components) ----------
class MsrDet : public dl::detect::DetectImpl {
 public:
  explicit MsrDet(const Blob& b) {
    m_model = makeModel(b);
    m_image_preprocessor = new dl::image::ImagePreprocessor(m_model, {0, 0, 0}, {1, 1, 1}, true);
    m_postprocessor = new dl::detect::MSRPostprocessor(m_model, m_image_preprocessor, 0.5f, 0.5f, 10,
        {{8, 8, 9, 9, {{16, 16}, {32, 32}}}, {16, 16, 9, 9, {{64, 64}, {128, 128}}}});
  }
};
class MnpStage {
 public:
  explicit MnpStage(const Blob& b) {
    m_model = makeModel(b);
    m_pre = new dl::image::ImagePreprocessor(m_model, {0, 0, 0}, {1, 1, 1}, true);
    m_post = new dl::detect::MNPPostprocessor(m_model, m_pre, 0.5f, 0.5f, 10, {{1, 1, 0, 0, {{48, 48}}}});
  }
  ~MnpStage() { delete m_model; delete m_pre; delete m_post; }
  std::list<dl::detect::result_t>& run(const dl::image::img_t& img, std::list<dl::detect::result_t>& candidates) {
    m_post->clear_result();
    for (auto& c : candidates) {
      int cx = (c.box[0] + c.box[2]) >> 1, cy = (c.box[1] + c.box[3]) >> 1;
      int side = DL_MAX(c.box[2] - c.box[0], c.box[3] - c.box[1]);
      c.box[0] = cx - (side >> 1); c.box[1] = cy - (side >> 1); c.box[2] = c.box[0] + side; c.box[3] = c.box[1] + side;
      c.limit_box(img.width, img.height);
      m_pre->preprocess(img, c.box);
      m_model->run();
      m_post->postprocess();
    }
    m_post->nms();
    return m_post->get_result(img.width, img.height);
  }
 private:
  dl::Model* m_model; dl::image::ImagePreprocessor* m_pre; dl::detect::MNPPostprocessor* m_post;
};
class PicoDet : public dl::detect::DetectImpl {
 public:
  explicit PicoDet(const Blob& b) {
    m_model = makeModel(b);
    m_image_preprocessor = new dl::image::ImagePreprocessor(m_model, {0, 0, 0}, {1, 1, 1});
    m_postprocessor = new dl::detect::PicoPostprocessor(m_model, m_image_preprocessor, 0.7f, 0.5f, 10,
        {{8, 8, 4, 4}, {16, 16, 8, 8}, {32, 32, 16, 16}});
  }
};
class EspDet : public dl::detect::DetectImpl {
 public:
  explicit EspDet(const Blob& b) {
    m_model = makeModel(b);
    m_image_preprocessor = new dl::image::ImagePreprocessor(m_model, {0, 0, 0}, {255, 255, 255});
    m_image_preprocessor->enable_letterbox({114, 114, 114});
    m_postprocessor = new dl::detect::ESPDetPostProcessor(m_model, m_image_preprocessor, 0.5f, 0.7f, 10,
        {{8, 8, 4, 4}, {16, 16, 8, 8}, {32, 32, 16, 16}});
  }
};

// ---------- modes ----------
static const char* const kModeName[] = {"camera only", "face MSR+MNP", "pedestrian pico", "face ESPDet 224", "hand ESPDet 224"};
static const int kModes = 5;
static int mode = 0;
static dl::detect::DetectImpl* det = nullptr;   // single-stage detector or the MSR first stage
static MnpStage* mnpStage = nullptr;
static Blob blobA, blobB;
static size_t loadPsram = 0, loadInternal = 0, blobBytes = 0;
static bool showDisplay = true;
static bool bigEndian = true;                 // RGB565 byte order handed to the models (e toggles)
static bool lowContention = false;            // camera in single-buffer grab-when-empty mode (g toggles)

static void freeMode() {
  delete det; det = nullptr;
  delete mnpStage; mnpStage = nullptr;
  if (blobA.p) heap_caps_free(blobA.p); if (blobB.p) heap_caps_free(blobB.p);
  blobA = Blob(); blobB = Blob();
}

static void setMode(int m) {
  freeMode();
  mode = m;
  size_t ps0 = freePsram(), in0 = freeInternal();
  uint32_t t0 = millis();
  switch (m) {
    case 1: blobA = loadBlob(msr_start, msr_end); blobB = loadBlob(mnp_start, mnp_end); det = new MsrDet(blobA); mnpStage = new MnpStage(blobB); break;
    case 2: blobA = loadBlob(ped_start, ped_end); det = new PicoDet(blobA); break;
    case 3: blobA = loadBlob(espface_start, espface_end); det = new EspDet(blobA); break;
    case 4: blobA = loadBlob(hand_start, hand_end); det = new EspDet(blobA); break;
    default: break;
  }
  blobBytes = blobA.n + blobB.n;
  loadPsram = ps0 - freePsram(); loadInternal = in0 - freeInternal();
  Serial.printf("mode %d: %s | load %lu ms | model file %u KB | RAM taken: psram %u KB (of which file copy %u KB), internal %u KB\n",
                m, kModeName[m], millis() - t0, (unsigned)(blobBytes / 1024), (unsigned)(loadPsram / 1024), (unsigned)(blobBytes / 1024), (unsigned)(loadInternal / 1024));
}

// ---------- camera ----------
static camera_config_t camCfg = {
  .pin_pwdn = -1, .pin_reset = -1, .pin_xclk = -1,
  .pin_sccb_sda = -1, .pin_sccb_scl = -1,          // share M5Unified's I2C bus (port 1)
  .pin_d7 = 47, .pin_d6 = 48, .pin_d5 = 16, .pin_d4 = 15,
  .pin_d3 = 42, .pin_d2 = 41, .pin_d1 = 40, .pin_d0 = 39,
  .pin_vsync = 46, .pin_href = 38, .pin_pclk = 45,
  .xclk_freq_hz = 20000000, .ledc_timer = LEDC_TIMER_0, .ledc_channel = LEDC_CHANNEL_0,
  .pixel_format = PIXFORMAT_RGB565, .frame_size = FRAMESIZE_QVGA, .jpeg_quality = 0,
  .fb_count = 2, .fb_location = CAMERA_FB_IN_PSRAM, .grab_mode = CAMERA_GRAB_LATEST,
  .sccb_i2c_port = 1,
};

// ---------- statistics ----------
struct Stats { uint32_t frames, capUs, inferUs, drawUs, dets, maxInferUs; float bestScore; };
static Stats st{};
static uint32_t statSince = 0;
static bool autoRun = false; static int autoMode = 0; static uint32_t autoSince = 0;
struct Summary { float fps, inferMs, maxMs; unsigned psramKb, internalKb, fileKb; float detsPerFrame; };
static Summary summary[kModes];

static void report(bool final) {
  uint32_t dt = millis() - statSince; if (!st.frames || dt == 0) return;
  float fps = st.frames * 1000.0f / dt;
  Serial.printf("%-16s %5.1f fps | capture %5.1f ms  infer %6.1f ms (max %6.1f)  display %5.1f ms | %.2f detections/frame (best score %.2f) | free psram %u KB internal %u KB (min ever %u KB)\n",
                kModeName[mode], fps, st.capUs / 1000.0f / st.frames, st.inferUs / 1000.0f / st.frames, st.maxInferUs / 1000.0f, st.drawUs / 1000.0f / st.frames,
                (float)st.dets / st.frames, st.bestScore, (unsigned)(freePsram() / 1024), (unsigned)(freeInternal() / 1024), (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
  if (final) summary[mode] = {fps, st.inferUs / 1000.0f / st.frames, st.maxInferUs / 1000.0f, (unsigned)((loadPsram - blobBytes) / 1024), (unsigned)(loadInternal / 1024), (unsigned)(blobBytes / 1024), (float)st.dets / st.frames};
  st = Stats{}; statSince = millis();
}

void setup() {
  auto cfg = M5.config(); M5.begin(cfg);
  Serial.begin(115200); Serial.setTxTimeoutMs(0); delay(300);
  M5.Display.setRotation(0); M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2);
  M5.Display.setCursor(8, 8); M5.Display.println("bench-vision");
  Serial.printf("bench-vision: psram total %u KB free %u KB, internal free %u KB\n", (unsigned)(ESP.getPsramSize() / 1024), (unsigned)(freePsram() / 1024), (unsigned)(freeInternal() / 1024));
  esp_err_t e = esp_camera_init(&camCfg);
  Serial.printf("camera init %s, free psram now %u KB\n", e == ESP_OK ? "ok" : "FAILED", (unsigned)(freePsram() / 1024));
  setMode(0); statSince = millis();
  Serial.println("keys: 0-4 mode, a auto run, d display, s status");
}

void loop() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch >= '0' && ch < '0' + kModes) { autoRun = false; report(false); setMode(ch - '0'); st = Stats{}; statSince = millis(); }
    else if (ch == 'd') { showDisplay = !showDisplay; Serial.printf("display %d\n", (int)showDisplay); if (!showDisplay) M5.Display.fillScreen(TFT_BLACK); }
    else if (ch == 's') report(false);
    else if (ch == 't') { static bool low = false; low = !low; if (det) det->set_score_thr(low ? 0.25f : 0.5f); Serial.printf("first-stage score threshold %.2f\n", low ? 0.25f : 0.5f); }
    else if (ch == 'e') { bigEndian = !bigEndian; Serial.printf("pixel order %s\n", bigEndian ? "RGB565 big-endian" : "RGB565 little-endian"); }
    else if (ch == 'g') {
      lowContention = !lowContention;
      esp_camera_deinit();
      camCfg.fb_count = lowContention ? 1 : 2; camCfg.grab_mode = lowContention ? CAMERA_GRAB_WHEN_EMPTY : CAMERA_GRAB_LATEST;
      esp_err_t e = esp_camera_init(&camCfg);
      Serial.printf("camera %s (%s)\n", e == ESP_OK ? "re-initialised" : "FAILED", lowContention ? "1 buffer, grab when empty" : "2 buffers, grab latest");
      st = Stats{}; statSince = millis();
    }
    else if (ch == 'a') { autoRun = true; autoMode = 0; setMode(0); st = Stats{}; statSince = autoSince = millis(); Serial.println("--- auto run: 8 s per mode ---"); }
  }
  uint32_t t0 = micros();
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) { delay(5); return; }
  uint32_t t1 = micros();
  dl::image::img_t img; img.data = fb->buf; img.width = fb->width; img.height = fb->height; img.pix_type = bigEndian ? dl::image::DL_IMAGE_PIX_TYPE_RGB565BE : dl::image::DL_IMAGE_PIX_TYPE_RGB565LE;
  std::list<dl::detect::result_t> empty; std::list<dl::detect::result_t>* res = &empty;
  if (det) {
    auto& first = det->run(img);
    res = mnpStage ? &mnpStage->run(img, first) : &first;
  }
  uint32_t t2 = micros();
  if (showDisplay) {
    M5.Display.startWrite();
    M5.Display.pushImage(0, 0, fb->width, fb->height, (uint16_t*)fb->buf);
    for (auto& r : *res) {
      M5.Display.drawRect(r.box[0], r.box[1], r.box[2] - r.box[0], r.box[3] - r.box[1], TFT_GREEN);
      M5.Display.drawRect(r.box[0] + 1, r.box[1] + 1, r.box[2] - r.box[0] - 2, r.box[3] - r.box[1] - 2, TFT_GREEN);
      for (size_t k = 0; k + 1 < r.keypoint.size(); k += 2) M5.Display.fillCircle(r.keypoint[k], r.keypoint[k + 1], 2, TFT_YELLOW);
    }
    M5.Display.setTextSize(1); M5.Display.setTextColor(TFT_WHITE, TFT_BLACK); M5.Display.setCursor(2, 2);
    M5.Display.printf(" %s  %lu ms ", kModeName[mode], (unsigned long)((t2 - t1) / 1000));
    M5.Display.endWrite();
  }
  uint32_t t3 = micros();
  esp_camera_fb_return(fb);
  for (auto& r : *res) if (r.score > st.bestScore) st.bestScore = r.score;
  st.frames++; st.capUs += t1 - t0; st.inferUs += t2 - t1; st.drawUs += t3 - t2; st.dets += res->size();
  if (t2 - t1 > st.maxInferUs) st.maxInferUs = t2 - t1;

  if (autoRun) {
    if (millis() - autoSince >= 8000) {
      report(true);
      if (++autoMode >= kModes) {
        autoRun = false;
        Serial.println("--- summary ---");
        Serial.println("mode             |   fps | infer ms | max ms | model file KB | working RAM: psram KB / internal KB | dets/frame");
        for (int i = 0; i < kModes; ++i)
          Serial.printf("%-16s | %5.1f | %8.1f | %6.1f | %13u | %10u / %-10u | %.2f\n", kModeName[i], summary[i].fps, summary[i].inferMs, summary[i].maxMs, summary[i].fileKb, summary[i].psramKb, summary[i].internalKb, summary[i].detsPerFrame);
        Serial.println("--- end ---");
        setMode(1);
      } else setMode(autoMode);
      st = Stats{}; statSince = autoSince = millis();
    }
  } else if (millis() - statSince >= 3000) report(false);
}
