// Camera: GC0308 on the CoreS3, brought up on demand and sharing M5Unified's
// internal I2C bus handle (port 1) so touch, PMIC and the top sensor keep
// working. Bench 16 Nov: init 280 ms, QVGA RGB565 frame immediate, JPEG 75 ms.
#pragma once
#include <Arduino.h>
#include <esp_camera.h>

namespace Camera {
void begin();                               // no hardware access yet
bool ensure();                              // init if needed; true when the camera is live
void release();                             // deinit (frees ~300 KB PSRAM, stops the sensor)
void hold(bool on);                         // keep the sensor streaming (live view); otherwise it is released after each grab
void update(uint32_t nowMs);                // auto-release after idle
bool isLive();
camera_fb_t* grab();                        // caller must call give() after use
void give(camera_fb_t* fb);
bool saveJpeg(const char* path, int quality = 80);
const char* lastSaved();                    // path of the most recent photo written this run, "" if none
uint32_t savedCount();                      // photos written this run
}
