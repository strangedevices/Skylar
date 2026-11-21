#include "ArchiveScreen.h"
#include <SD.h>
#include "../core/Archive.h"
#include "../core/Recorder.h"
#include "../core/Log.h"

using Archive::Kind;

// Draw a JPEG from the card via a PSRAM buffer (the fs-based overload needs
// FS.h ahead of M5GFX and is fragile; files here are ~15 KB).
static void drawJpgFromSd(LGFX_Sprite& p, const char* path, int x, int y, int maxW, int maxH, float scale) {
  File f = SD.open(path, FILE_READ);
  if (!f) return;
  size_t n = f.size();
  uint8_t* buf = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  if (buf && f.read(buf, n) == n) p.drawJpg(buf, n, x, y, maxW, maxH, 0, 0, scale, scale, top_left);
  if (buf) free(buf);
  f.close();
}

ButtonSpec ArchiveScreen::button(Side side, int idx) const {
  if (side == Side::Left) return idx == 1 ? ButtonSpec{"newer"} : ButtonSpec{"older"};
  const auto& items = Archive::items();
  if (idx == 1) {
    if (Recorder::state() == Recorder::State::Playing) return {"stop"};
    if (!items.empty() && items[_index].kind == Kind::Recording) return {"play"};
    return {"re scan"};
  }
  return {_confirmUntil > millis() ? "sure?" : "del ete"};
}

void ArchiveScreen::onEnter() {
  Archive::rescan();
  if (_index >= (int)Archive::items().size()) _index = 0;
  _dirty = true;
}

void ArchiveScreen::showNewestImage() {
  Archive::rescan();
  const auto& items = Archive::items();
  for (int i = 0; i < (int)items.size(); ++i) if (items[i].kind == Kind::Image) { _index = i; break; }
  _dirty = true;
}

void ArchiveScreen::step(int delta) {
  int n = (int)Archive::items().size();
  if (n == 0) return;
  _index = ((_index + delta) % n + n) % n;
  _dirty = true;
}

void ArchiveScreen::onButton(Side side, int idx) {
  const auto& items = Archive::items();
  if (side == Side::Left) { step(idx == 1 ? -1 : +1); return; }
  if (idx == 1) {
    if (Recorder::state() == Recorder::State::Playing) Recorder::stopPlayback();
    else if (!items.empty() && items[_index].kind == Kind::Recording) {
      char wav[128]; snprintf(wav, sizeof wav, "%s/audio.wav", items[_index].path);
      if (!Recorder::play(wav)) { strcpy(_note, "cannot play"); _noteUntil = millis() + 2000; }
    } else onEnter();
    _dirty = true; return;
  }
  // delete with confirmation
  if (items.empty()) return;
  if (_confirmUntil > millis()) {
    bool ok = Archive::remove(_index);
    strcpy(_note, ok ? "deleted" : "delete failed"); _noteUntil = millis() + 2000;
    _confirmUntil = 0;
    if (_index >= (int)Archive::items().size()) _index = 0;
  } else {
    _confirmUntil = millis() + 3000;
  }
  _dirty = true;
}

void ArchiveScreen::onPanelDrag(int16_t, int16_t, int16_t dx, int16_t) {
  _dragAcc += dx;
  if (_dragAcc > 60) { step(+1); _dragAcc = 0; }      // drag right = older
  if (_dragAcc < -60) { step(-1); _dragAcc = 0; }
}

void ArchiveScreen::onPanelRelease(int16_t, int16_t, bool) { _dragAcc = 0; }

void ArchiveScreen::draw(LGFX_Sprite& p, uint32_t now) {
  bool confirmExpired = _confirmUntil && now > _confirmUntil;
  if (confirmExpired) { _confirmUntil = 0; _dirty = true; }
  if (_noteUntil && now > _noteUntil) { _noteUntil = 0; _dirty = true; }
  static Recorder::State lastState = Recorder::State::Idle;
  if (Recorder::state() != lastState) { lastState = Recorder::state(); _dirty = true; }
  if (!_dirty) return;
  _dirty = false;
  const auto& items = Archive::items();
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextDatum(top_left);
  if (items.empty()) {
    p.setTextSize(2); p.setTextColor(TFT_DARKGREY, TFT_BLACK);
    p.drawString("nothing on the card", 20, 100);
    return;
  }
  const auto& it = items[_index];
  // header
  p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  char hdr[48]; snprintf(hdr, sizeof hdr, "%d / %d   %s", _index + 1, (int)items.size(), it.kind == Kind::Image ? "image" : "recording");
  p.drawString(hdr, 4, 4);
  p.drawString(it.label, 4, 16);
  if (it.kind == Kind::Image) {
    drawJpgFromSd(p, it.path, 0, 29, 240, 180, 0.75f);
    char sz[32]; snprintf(sz, sizeof sz, "%lu KB", (unsigned long)(it.bytes / 1024)); p.drawString(sz, 4, 214);
  } else {
    float secs = it.bytes > 44 ? (it.bytes - 44) / (32000.0f * (it.channels == 2 ? 2 : 1)) : 0;
    p.setTextSize(3); p.setTextColor(TFT_CYAN, TFT_BLACK);
    char dur[24]; snprintf(dur, sizeof dur, "%d:%02d", (int)secs / 60, (int)secs % 60);
    p.drawString(dur, 20, 60);
    p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    char info[48]; snprintf(info, sizeof info, "audio %lu KB, %d image grabs", (unsigned long)(it.bytes / 1024), it.grabs);
    p.drawString(info, 20, 100);
    if (it.grabs > 0) {
      char g[128]; snprintf(g, sizeof g, "%s/grab_000.jpg", it.path);
      drawJpgFromSd(p, g, 60, 120, 120, 90, 0.375f);
    }
    if (Recorder::state() == Recorder::State::Playing) { p.setTextColor(TFT_GREEN, TFT_BLACK); p.drawString("playing", 20, 214); }
  }
  if (_noteUntil) { p.setTextColor(TFT_YELLOW, TFT_BLACK); p.drawString(_note, 120, 214); }
  if (_confirmUntil) { p.setTextColor(TFT_RED, TFT_BLACK); p.drawString("press delete again to confirm", 60, 226); }
  p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString("drag left/right to browse", 4, 226);
}
