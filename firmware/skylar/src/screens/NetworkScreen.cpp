#include "NetworkScreen.h"
#include "../core/Net.h"
#include "../core/Config.h"
#include "../core/Clock.h"
#include "../core/Web.h"

ButtonSpec NetworkScreen::button(Side side, int idx) const {
  if (side == Side::Left && idx == 1) return {Net::enabled() ? "wifi off" : "wifi on"};
  if (side == Side::Right && idx == 1) return {_qr ? "back" : "web app"};
  return {nullptr};
}

void NetworkScreen::onButton(Side side, int idx) {
  if (side == Side::Left && idx == 1) Net::setEnabled(!Net::enabled());
  if (side == Side::Right && idx == 1) { _qr = !_qr; _lastDraw = 0; }
}

void NetworkScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (now - _lastDraw < 250) return;
  _lastDraw = now;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextDatum(top_left);
  if (_qr) {
    // The control page's address, with this start-up's code in it. A phone on the same network opens it by scanning.
    const char* url = Web::url();
    p.setTextSize(1);
    if (!url[0]) { p.setTextColor(TFT_LIGHTGREY, TFT_BLACK); p.drawString("Join a Wi-Fi network first:", 10, 100); p.drawString("the page is served over it.", 10, 114); return; }
    p.fillRect(18, 2, 204, 204, TFT_WHITE);
    p.qrcode(url, 24, 8, 192, 4);
    p.setTextColor(TFT_WHITE, TFT_BLACK);
    size_t n = strlen(url);
    for (size_t at = 0, line = 0; at < n && line < 3; at += 38, ++line) { char b[40]; size_t k = std::min<size_t>(38, n - at); memcpy(b, url + at, k); b[k] = 0; p.drawString(b, 6, 210 + (int)line * 10); }
    return;
  }
  bool on = Net::online();
  auto s = Net::state();
  // tier banner
  uint16_t tc = on ? TFT_GREEN : TFT_RED;
  p.fillRoundRect(8, 8, 224, 34, 6, on ? 0x0320 : 0x4000);
  p.setTextSize(2); p.setTextColor(TFT_WHITE, on ? 0x0320 : 0x4000);
  p.drawString(on ? "ONLINE" : "LOCAL ONLY", 18, 17);
  p.fillCircle(212, 25, 7, tc);
  // state
  p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  char line[64];
  snprintf(line, sizeof line, "Wi-Fi: %s", Net::stateName()); p.drawString(line, 10, 54);
  p.setTextSize(2); p.setTextColor(TFT_WHITE, TFT_BLACK);
  p.drawString(Net::ssid()[0] ? Net::ssidPlain() : "-", 10, 68);
  p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  snprintf(line, sizeof line, "address  %s", Net::ip().c_str()); p.drawString(line, 10, 96);
  // signal bars
  int rssi = Net::rssi(); int bars = rssi == 0 ? 0 : (rssi > -55 ? 4 : (rssi > -67 ? 3 : (rssi > -78 ? 2 : 1)));
  snprintf(line, sizeof line, "signal   %s", rssi ? "" : "-"); p.drawString(line, 10, 110);
  for (int i = 0; i < 4; ++i) p.fillRect(66 + i * 9, 117 - (i + 1) * 3, 6, (i + 1) * 3, i < bars ? TFT_GREEN : 0x2124);
  if (rssi) { snprintf(line, sizeof line, "%d dBm", rssi); p.drawString(line, 108, 110); }
  auto ck = Clock::now();
  if (Clock::isSet()) snprintf(line, sizeof line, "clock    %04d-%02d-%02d %02d:%02d %s", ck.date.year, ck.date.month, ck.date.date, ck.time.hours, ck.time.minutes, Net::timeSynced() ? "(network)" : "(manual)");
  else snprintf(line, sizeof line, "clock    not set");
  p.drawString(line, 10, 124);
  snprintf(line, sizeof line, "networks in skylar.json: %d", (int)config.wifi.size()); p.drawString(line, 10, 144);
  for (size_t i = 0; i < config.wifi.size() && i < 3; ++i) {
    bool cur = Net::ssid()[0] && (s == Net::State::Connected || s == Net::State::Online) && config.wifi[i].ssid.length() == strlen(Net::ssid());
    p.setTextColor(cur ? TFT_GREEN : TFT_DARKGREY, TFT_BLACK);
    snprintf(line, sizeof line, " %d. %.30s", (int)i + 1, config.wifi[i].ssid.c_str()); p.drawString(line, 10, 156 + (int)i * 12);
  }
  p.setTextColor(TFT_DARKGREY, TFT_BLACK);
  snprintf(line, sizeof line, "internal RAM free %u KB (min %u KB)", (unsigned)(Net::internalFreeNow() / 1024), (unsigned)(Net::internalMinEver() / 1024));
  p.drawString(line, 10, 200);
  p.drawString("web app: phone control page, by QR code", 10, 224);
}
