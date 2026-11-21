#include "CameraScreen.h"
#include <SD.h>
#include "../core/Camera.h"
#include "../core/Log.h"
#include "../core/Sound.h"

static constexpr uint32_t kLiveMs = 100;     // 10 fps live view

ButtonSpec CameraScreen::button(Side side, int idx) const {
  if (side == Side::Left && idx == 1) return {"shut ter"};
  if (side == Side::Left && idx == 2) return {_live ? "pause" : "live"};
  return {nullptr};
}

void CameraScreen::onEnter() {
  Camera::hold(true);
  _live = Camera::ensure();
  _frames = _partial = 0; _lastStat = millis();
  strcpy(_status, _live ? "live" : "camera failed");
}

void CameraScreen::onLeave() {
  Camera::hold(false);      // releases the sensor
  _live = false;
}

void CameraScreen::onButton(Side side, int idx) {
  if (side == Side::Left && idx == 1) shutter();
  else if (side == Side::Left && idx == 2) {
    _live = !_live;
    if (_live) { Camera::hold(true); Camera::ensure(); } else Camera::hold(false);
    strcpy(_status, _live ? "live" : "paused");
  }
}

void CameraScreen::onPanelRelease(int16_t, int16_t, bool wasClick) { if (wasClick) shutter(); }

void CameraScreen::shutter() {
  SD.mkdir("/skylar/images");
  char p[64]; snprintf(p, sizeof p, "/skylar/images/img_%lu.jpg", (unsigned long)millis());
  if (!_live) { Camera::hold(true); Camera::ensure(); }
  Sound::shutter();
  bool ok = Camera::saveJpeg(p);
  if (!_live) Camera::hold(false);
  if (ok) snprintf(_status, sizeof _status, "saved %s", p + 15); else strcpy(_status, "save failed");
  LOGF("camera: shutter %s %s", ok ? "saved" : "FAILED", p);
  _flashUntil = millis() + 150;
}

void CameraScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (_live && now - _lastFrame >= kLiveMs) {
    _lastFrame = now;
    camera_fb_t* fb = Camera::grab();
    if (fb) {
      if (fb->len == (size_t)fb->width * fb->height * 2) {
        // 320x240 frame scaled by 0.75 into 240x180, centred vertically.
        p.pushImageRotateZoom(120, 119, fb->width / 2.0f, fb->height / 2.0f, 0, 0.75f, 0.75f,
                              fb->width, fb->height, (const uint16_t*)fb->buf);
        _frames++;
      } else _partial++;
      Camera::give(fb);
    }
    p.fillRect(0, 0, 240, 29, TFT_BLACK); p.fillRect(0, 209, 240, 29, TFT_BLACK);
  } else if (!_live) {
    p.fillScreen(TFT_BLACK);
  }
  if (now < _flashUntil) p.drawRect(0, 29, 240, 180, TFT_WHITE);
  p.setFont(&fonts::Font0); p.setTextSize(1); p.setTextDatum(top_left);
  p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  p.drawString(_status, 4, 4);
  char s[40]; snprintf(s, sizeof s, "%lu frames, %lu partial", (unsigned long)_frames, (unsigned long)_partial);
  p.drawString(s, 4, 224);
  if (now - _lastStat >= 10000 && _live) { _lastStat = now; LOGF("camera: live %lu frames, %lu partial in 10 s", (unsigned long)_frames, (unsigned long)_partial); _frames = _partial = 0; }
}
