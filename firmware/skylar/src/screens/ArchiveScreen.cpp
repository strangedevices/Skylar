#include "ArchiveScreen.h"
#include <SD.h>
#include "../core/Archive.h"
#include "../core/Recorder.h"
#include "../core/Log.h"
#include "../core/Scribe.h"
#include "../core/Net.h"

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

// Opening the page reads nothing from the card: the index is kept up to date in the background
// (reading it here stalled the whole device for four seconds).
void ArchiveScreen::onEnter() {
  if (!Archive::ready() && !Archive::scanning()) Archive::refresh();
  if (_index >= (int)Archive::items().size()) _index = 0;
  _dirty = true;
}

void ArchiveScreen::showNewestImage() {
  _wantNewest = true;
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
    } else { Archive::refresh(); strcpy(_note, "reading the card"); _noteUntil = millis() + 2500; }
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

void ArchiveScreen::onPanelRelease(int16_t, int16_t, bool wasClick) {
  _dragAcc = 0;
  // A tap on a recording that has no transcript asks for one.
  const auto& items = Archive::items();
  if (!wasClick || items.empty() || items[_index].kind != Kind::Recording) return;
  char wav[112]; snprintf(wav, sizeof wav, "%s/audio.wav", items[_index].path);
  if (Scribe::hasTranscript(wav) || Scribe::busy()) return;
  if (Scribe::start(wav)) strcpy(_note, "transcribing"); else strcpy(_note, Net::online() ? "cannot transcribe this" : "not online");
  _noteUntil = millis() + 2500; _dirty = true;
}

void ArchiveScreen::draw(LGFX_Sprite& p, uint32_t now) {
  bool confirmExpired = _confirmUntil && now > _confirmUntil;
  if (confirmExpired) { _confirmUntil = 0; _dirty = true; }
  if (_noteUntil && now > _noteUntil) { _noteUntil = 0; _dirty = true; }
  { static uint32_t lastTick = 0; if (Scribe::busy() && now - lastTick > 700) { lastTick = now; _dirty = true; } }
  static Recorder::State lastState = Recorder::State::Idle;
  if (Recorder::state() != lastState) { lastState = Recorder::state(); _dirty = true; }
  if (Archive::revision() != _rev) { _rev = Archive::revision(); if (_index >= (int)Archive::items().size()) _index = 0; _dirty = true; }
  if (!Archive::ready()) {                       // the first read after start-up is still going
    static uint32_t lastTick = 0;
    if (now - lastTick < 300 && !_dirty) return;
    lastTick = now; _dirty = false;
    p.fillScreen(TFT_BLACK); p.setFont(&fonts::Font0); p.setTextDatum(top_left);
    p.setTextSize(2); p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString("reading the card", 20, 96);
    p.setTextSize(1); char c[32]; snprintf(c, sizeof c, "%d found so far", Archive::found()); p.drawString(c, 20, 122);
    return;
  }
  if (_wantNewest) {
    _wantNewest = false;
    const auto& all = Archive::items();
    for (int i = 0; i < (int)all.size(); ++i) if (all[i].kind == Kind::Image) { _index = i; break; }
    _dirty = true;
  }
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
    // The transcript, when there is one, takes the place of the thumbnail.
    char wav[112]; snprintf(wav, sizeof wav, "%s/audio.wav", it.path);
    char tp[112]; Scribe::transcriptPath(wav, tp, sizeof tp);
    File tf = SD.open(tp, FILE_READ);
    if (tf) {
      tf.readStringUntil('\n'); tf.readStringUntil('\n');             // the header line and the blank after it
      char t[400]; size_t k = tf.read((uint8_t*)t, sizeof t - 1); t[k] = 0; tf.close();
      for (char* c = t; *c; ++c) if ((uint8_t)*c < 32 || (uint8_t)*c > 126) *c = ' ';
      p.setTextColor(TFT_WHITE, TFT_BLACK);
      for (int line = 0, at = 0; line < 9 && t[at]; ++line) {
        while (t[at] == ' ') ++at;
        int n = 0, sp = -1; while (t[at + n] && n < 38) { if (t[at + n] == ' ') sp = n; ++n; }
        if (t[at + n] && t[at + n] != ' ' && sp > 0) n = sp;
        char b[40]; memcpy(b, t + at, n); b[n] = 0; p.drawString(b, 6, 116 + line * 10);
        at += n;
      }
    } else {
      if (it.grabs > 0) {
        char g[128]; snprintf(g, sizeof g, "%s/grab_000.jpg", it.path);
        drawJpgFromSd(p, g, 60, 120, 120, 90, 0.375f);
      }
      p.setTextColor(TFT_DARKGREY, TFT_BLACK);
      if (Scribe::busy() && !strcmp(Scribe::current(), wav)) { char s[40]; snprintf(s, sizeof s, "transcribing, %d%% sent", (int)(Scribe::progress() * 100)); p.setTextColor(TFT_YELLOW, TFT_BLACK); p.drawString(s, 20, 108); }
      else if (Net::online()) p.drawString("tap to transcribe", 20, 108);
    }
    if (Recorder::state() == Recorder::State::Playing) { p.setTextColor(TFT_GREEN, TFT_BLACK); p.drawString("playing", 20, 214); }
  }
  if (_noteUntil) { p.setTextColor(TFT_YELLOW, TFT_BLACK); p.drawString(_note, 120, 214); }
  if (_confirmUntil) { p.setTextColor(TFT_RED, TFT_BLACK); p.drawString("press delete again to confirm", 60, 226); }
  p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString("drag left/right to browse", 4, 226);
}
