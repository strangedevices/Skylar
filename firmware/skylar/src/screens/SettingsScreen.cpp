#include "SettingsScreen.h"
#include "../core/Clock.h"
#include <M5StackChan.h>
#include "../core/Settings.h"
#include "../core/Personality.h"
#include "../core/Speech.h"
#include "../core/Log.h"

namespace {
constexpr int kTrackX = 12, kTrackW = 216;
constexpr int kVolY = 24, kGainY = 74, kTrackH = 16;
constexpr int kClockY = 126, kFieldH = 26;
const int kFieldX[5] = {8, 66, 100, 144, 178};
const int kFieldW[5] = {52, 28, 28, 28, 28};
constexpr uint16_t kAccent = 0x3E5F;

int daysIn(int y, int m) {
  static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return d[(m - 1) % 12];
}
// The clock as shown: the RTC if it has been set, otherwise a sensible starting point.
m5::rtc_datetime_t shownClock() {
  auto dt = Clock::now();
  if (dt.date.year < 2024 || dt.date.year > 2099) { dt.date.year = 2026; dt.date.month = 1; dt.date.date = 1; dt.time.hours = 12; dt.time.minutes = 0; dt.time.seconds = 0; }
  return dt;
}
}  // namespace

ButtonSpec SettingsScreen::button(Side side, int idx) const {
  if (side == Side::Right) return idx == 1 ? ButtonSpec{"+"} : ButtonSpec{"-"};
  return idx == 1 ? ButtonSpec{"test"} : ButtonSpec{nullptr};
}

void SettingsScreen::onEnter() { _drag = 0; _lastDraw = 0; }

void SettingsScreen::slide(int16_t x, int16_t) {
  float f = (x - kTrackX) / (float)kTrackW; if (f < 0) f = 0; if (f > 1) f = 1;
  if (_drag == 1) Settings::setVolume((int)(f * 255 + 0.5f));
  else if (_drag == 2) Settings::setMicGain(1 + (int)(f * 7 + 0.5f));
}

void SettingsScreen::onPanelPress(int16_t x, int16_t y) {
  _drag = (y >= kVolY - 10 && y < kVolY + kTrackH + 10) ? 1 : ((y >= kGainY - 10 && y < kGainY + kTrackH + 10) ? 2 : 0);
  if (_drag) slide(x, y);
}
void SettingsScreen::onPanelDrag(int16_t x, int16_t y, int16_t, int16_t) { if (_drag) slide(x, y); }
void SettingsScreen::onPanelRelease(int16_t x, int16_t y, bool wasClick) {
  if (_drag) { LOGF("settings: %s %d", _drag == 1 ? "volume" : "mic gain", _drag == 1 ? Settings::volume() : Settings::micGain()); _drag = 0; return; }
  if (wasClick && y >= kClockY - 6 && y < kClockY + kFieldH + 6)
    for (int i = 0; i < 5; ++i) if (x >= kFieldX[i] - 3 && x < kFieldX[i] + kFieldW[i] + 3) _field = i;
}

void SettingsScreen::adjustClock(int delta) {
  auto dt = shownClock();
  int y = dt.date.year, mo = dt.date.month, d = dt.date.date, h = dt.time.hours, mi = dt.time.minutes;
  switch (_field) {
    case 0: y += delta; if (y < 2024) y = 2024; if (y > 2099) y = 2099; break;
    case 1: mo += delta; if (mo < 1) mo = 12; if (mo > 12) mo = 1; break;
    case 2: d += delta; if (d < 1) d = daysIn(y, mo); if (d > daysIn(y, mo)) d = 1; break;
    case 3: h = (h + delta + 24) % 24; break;
    default: mi = (mi + delta + 60) % 60; break;
  }
  if (d > daysIn(y, mo)) d = daysIn(y, mo);
  m5::rtc_datetime_t nd; nd.date.year = y; nd.date.month = mo; nd.date.date = d; nd.date.weekDay = 0;
  nd.time.hours = h; nd.time.minutes = mi; nd.time.seconds = (_field >= 3) ? 0 : dt.time.seconds;
  // weekday (Sakamoto): 0 = Sunday
  { static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4}; int yy = y - (mo < 3); nd.date.weekDay = (yy + yy / 4 - yy / 100 + yy / 400 + t[mo - 1] + d) % 7; }
  Clock::set(nd);
  LOGF("settings: clock set to %04d-%02d-%02d %02d:%02d", y, mo, d, h, mi);
}

void SettingsScreen::onButton(Side side, int idx) {
  if (side == Side::Right) adjustClock(idx == 1 ? +1 : -1);
  else if (idx == 1) { if (!Speech::say("This is my voice at this volume.")) M5.Speaker.tone(880, 200); }
}

void SettingsScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (now - _lastDraw < 150) return;
  _lastDraw = now;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextSize(1); p.setTextDatum(top_left);
  char s[48];
  // sliders
  auto slider = [&](int y, const char* label, float f, bool active) {
    p.setTextColor(TFT_LIGHTGREY, TFT_BLACK); p.drawString(label, kTrackX, y - 14);
    p.drawRoundRect(kTrackX, y, kTrackW, kTrackH, 4, active ? TFT_WHITE : TFT_DARKGREY);
    int w = (int)(f * (kTrackW - 4)); if (w > 0) p.fillRoundRect(kTrackX + 2, y + 2, w, kTrackH - 4, 3, kAccent);
  };
  snprintf(s, sizeof s, "Volume  %d%%", Settings::volume() * 100 / 255);
  slider(kVolY, s, Settings::volume() / 255.0f, _drag == 1);
  snprintf(s, sizeof s, "Microphone gain  x%d", Settings::micGain());
  slider(kGainY, s, (Settings::micGain() - 1) / 7.0f, _drag == 2);
  // clock
  auto dt = shownClock(); bool valid = Clock::isSet();
  p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  p.drawString(valid ? "Clock: tap a field, then + or -" : "Clock NOT SET: tap a field, + or -", kTrackX, kClockY - 16);
  int vals[5] = {dt.date.year, dt.date.month, dt.date.date, dt.time.hours, dt.time.minutes};
  p.setTextSize(2); p.setTextDatum(middle_center);
  for (int i = 0; i < 5; ++i) {
    bool sel = i == _field;
    p.fillRoundRect(kFieldX[i], kClockY, kFieldW[i], kFieldH, 4, sel ? kAccent : 0x2124);
    p.setTextColor(sel ? TFT_BLACK : (valid ? TFT_WHITE : TFT_DARKGREY), sel ? kAccent : 0x2124);
    snprintf(s, sizeof s, i == 0 ? "%04d" : "%02d", vals[i]);
    p.drawString(s, kFieldX[i] + kFieldW[i] / 2, kClockY + kFieldH / 2 + 1);
  }
  p.setTextColor(TFT_DARKGREY, TFT_BLACK);
  p.drawString("-", 61, kClockY + 13); p.drawString("-", 95, kClockY + 13); p.drawString(":", 173, kClockY + 13);
  p.setTextSize(1); p.setTextDatum(top_left);
  snprintf(s, sizeof s, ":%02d", dt.time.seconds); p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString(s, 210, kClockY + 9);
  // battery
  int bat = M5.Power.getBatteryLevel(); bool usb = Personality::onUsbPower();
  float v = M5StackChan.getBatteryVoltage(), ma = M5StackChan.getBatteryCurrent() * 1000;
  int by = 176;
  p.drawRoundRect(kTrackX, by, 64, 28, 4, TFT_LIGHTGREY); p.fillRect(kTrackX + 64, by + 8, 4, 12, TFT_LIGHTGREY);
  uint16_t bc = bat > 50 ? TFT_GREEN : (bat > 20 ? TFT_YELLOW : TFT_RED);
  int bw = bat * 58 / 100; if (bw > 0) p.fillRoundRect(kTrackX + 3, by + 3, bw, 22, 3, bc);
  p.setTextSize(2); p.setTextColor(TFT_WHITE, TFT_BLACK);
  snprintf(s, sizeof s, "%d%%", bat); p.drawString(s, kTrackX + 78, by + 6);
  p.setTextSize(1);
  const char* state = ma < -15 ? "charging" : (usb ? "on USB power, full" : "on battery");
  p.setTextColor(usb ? TFT_GREEN : TFT_LIGHTGREY, TFT_BLACK); p.drawString(state, kTrackX + 132, by + 4);
  snprintf(s, sizeof s, "%.2f V  %+.0f mA", v, -ma); p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString(s, kTrackX + 132, by + 16);
  p.drawString("Network and API keys: their own page", kTrackX, 224);
}
