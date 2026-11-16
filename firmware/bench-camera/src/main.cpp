// Does the camera coexist with M5Unified's internal I2C (touch, PMIC)?
// Serial: 1 = camera init WITHOUT releasing In_I2C, 2 = init WITH release,
//         f = grab a frame, t = read LCD touch + PMIC 10 times, r = re-begin In_I2C,
//         d = esp_camera_deinit, j = grab + jpeg encode + time it
#include <M5Unified.h>
#include <esp_camera.h>

static camera_config_t cfg = {
  .pin_pwdn = -1, .pin_reset = -1, .pin_xclk = -1,
  .pin_sccb_sda = 12, .pin_sccb_scl = 11,
  .pin_d7 = 47, .pin_d6 = 48, .pin_d5 = 16, .pin_d4 = 15,
  .pin_d3 = 42, .pin_d2 = 41, .pin_d1 = 40, .pin_d0 = 39,
  .pin_vsync = 46, .pin_href = 38, .pin_pclk = 45,
  .xclk_freq_hz = 20000000, .ledc_timer = LEDC_TIMER_0, .ledc_channel = LEDC_CHANNEL_0,
  .pixel_format = PIXFORMAT_RGB565, .frame_size = FRAMESIZE_QVGA, .jpeg_quality = 0,
  .fb_count = 2, .fb_location = CAMERA_FB_IN_PSRAM, .grab_mode = CAMERA_GRAB_WHEN_EMPTY,
  .sccb_i2c_port = -1,
};
static bool camOk = false;

static void probeBus(const char* tag) {
  int touchOk = 0, pmicOk = 0;
  for (int i = 0; i < 10; ++i) {
    M5.update();
    auto t = M5.Touch.getDetail();
    if (M5.In_I2C.start(0x38, false, 100000)) { if (M5.In_I2C.stop()) touchOk++; }
    if (M5.In_I2C.start(0x34, false, 100000)) { if (M5.In_I2C.stop()) pmicOk++; }
    (void)t; delay(20);
  }
  Serial.printf("%s: touch acks %d/10, pmic acks %d/10, bat %d%%\n", tag, touchOk, pmicOk, M5.Power.getBatteryLevel());
}

void setup() {
  auto c = M5.config(); M5.begin(c); Serial.begin(115200); delay(300);
  M5.Display.setRotation(0); M5.Display.fillScreen(TFT_BLACK); M5.Display.setTextSize(2);
  M5.Display.setCursor(8, 8); M5.Display.println("bench-camera");
  Serial.println("bench-camera ready");
  probeBus("boot");
}

void loop() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '1' || ch == '2' || ch == '3') {
      if (ch == '2') { M5.In_I2C.release(); Serial.println("In_I2C released"); cfg.sccb_i2c_port = -1; cfg.pin_sccb_sda = 12; cfg.pin_sccb_scl = 11; }
      if (ch == '3') { cfg.sccb_i2c_port = 1; cfg.pin_sccb_sda = -1; cfg.pin_sccb_scl = -1; Serial.println("sharing I2C port 1 bus handle"); }
      uint32_t t0 = millis(); esp_err_t e = esp_camera_init(&cfg); camOk = e == ESP_OK;
      Serial.printf("camera init %s (0x%x) in %lu ms\n", camOk ? "OK" : "FAIL", e, millis() - t0);
      probeBus("after init");
    }
    if (ch == 'f' || ch == 'j') {
      uint32_t t0 = millis(); camera_fb_t* fb = esp_camera_fb_get();
      if (!fb) { Serial.println("frame: none"); continue; }
      Serial.printf("frame %ux%u %u bytes in %lu ms\n", fb->width, fb->height, fb->len, millis() - t0);
      M5.Display.pushImage(0, 0, fb->width, fb->height, (uint16_t*)fb->buf);
      if (ch == 'j') { uint8_t* jpg = nullptr; size_t n = 0; t0 = millis(); bool ok = frame2jpg(fb, 80, &jpg, &n);
        Serial.printf("jpeg %s %u bytes in %lu ms\n", ok ? "ok" : "fail", (unsigned)n, millis() - t0); if (jpg) free(jpg); }
      esp_camera_fb_return(fb);
    }
    if (ch == 't') probeBus("probe");
    if (ch == 'r') { M5.In_I2C.begin(I2C_NUM_1, 12, 11); Serial.println("In_I2C re-begun"); probeBus("after re-begin"); }
    if (ch == 'd') { uint32_t t0 = millis(); esp_err_t e = esp_camera_deinit(); Serial.printf("camera deinit 0x%x in %lu ms\n", e, millis() - t0); camOk = false; probeBus("after deinit"); }
  }
  delay(5);
}
