#include "Camera.h"
#include "Archive.h"
#include <SD.h>
#include "Log.h"

namespace {
bool live = false;
bool held = false;
uint32_t lastUse = 0;
constexpr uint32_t kIdleReleaseMs = 30000;
camera_config_t cfg = {
  .pin_pwdn = -1, .pin_reset = -1, .pin_xclk = -1,
  .pin_sccb_sda = -1, .pin_sccb_scl = -1,       // -1 + port: reuse the existing IDF bus handle
  .pin_d7 = 47, .pin_d6 = 48, .pin_d5 = 16, .pin_d4 = 15,
  .pin_d3 = 42, .pin_d2 = 41, .pin_d1 = 40, .pin_d0 = 39,
  .pin_vsync = 46, .pin_href = 38, .pin_pclk = 45,
  .xclk_freq_hz = 20000000, .ledc_timer = LEDC_TIMER_0, .ledc_channel = LEDC_CHANNEL_0,
  .pixel_format = PIXFORMAT_RGB565, .frame_size = FRAMESIZE_QVGA, .jpeg_quality = 0,
  .fb_count = 2, .fb_location = CAMERA_FB_IN_PSRAM, .grab_mode = CAMERA_GRAB_LATEST,
  .sccb_i2c_port = 1,
};
}  // namespace

void Camera::begin() {}
void Camera::hold(bool on) { held = on; if (!on) release(); }
bool Camera::isLive() { return live; }

bool Camera::ensure() {
  lastUse = millis();
  if (live) return true;
  uint32_t t0 = millis();
  esp_err_t e = esp_camera_init(&cfg);
  live = e == ESP_OK;
  LOGF("camera: init %s (%lu ms)", live ? "ok" : "failed", millis() - t0);
  if (live) { camera_fb_t* warm = esp_camera_fb_get(); if (warm) esp_camera_fb_return(warm); }  // first frame can be partial
  lastUse = millis();
  return live;
}

void Camera::release() {
  if (!live) return;
  esp_camera_deinit();
  live = false;
  LOGF("camera: released");
}

void Camera::update(uint32_t now) {
  if (live && held && (int32_t)(millis() - lastUse) > (int32_t)kIdleReleaseMs) release();
}

camera_fb_t* Camera::grab() {
  if (!ensure()) return nullptr;
  lastUse = millis();
  return esp_camera_fb_get();
}

void Camera::give(camera_fb_t* fb) { if (fb) esp_camera_fb_return(fb); }

namespace { char lastPath[96] = ""; uint32_t nSaved = 0; }
const char* Camera::lastSaved() { return lastPath; }
uint32_t Camera::savedCount() { return nSaved; }
bool Camera::saveJpeg(const char* path, int quality) {
  camera_fb_t* fb = grab();
  if (!fb) return false;
  uint8_t* jpg = nullptr; size_t n = 0;
  bool ok = frame2jpg(fb, quality, &jpg, &n);
  give(fb);
  if (!held) release();        // background streaming loses lines under display and SD load
  if (!ok) { LOGF("camera: jpeg encode failed"); return false; }
  File f = SD.open(path, FILE_WRITE);
  bool wrote = f && f.write(jpg, n) == n;
  if (f) f.close();
  free(jpg);
  if (!wrote) LOGF("camera: write failed %s", path);
  else { strncpy(lastPath, path, sizeof lastPath - 1); ++nSaved; if (!strncmp(path, "/skylar/images/", 15)) Archive::added(path, n); }
  return wrote;
}
