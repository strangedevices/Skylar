#include "MemoryScreen.h"
#include <M5Unified.h>
#include "../core/Settings.h"
#include "../core/Log.h"

namespace {
constexpr int kCols = 39, kLineH = 10, kTextY = 74, kTextLines = 14;
constexpr uint16_t kAccent = 0x3E5F;

// The panel font is ASCII only: typographic quotes and dashes in a summary become plain ones.
void plain(char* s) {
  uint8_t* r = (uint8_t*)s; char* w = s;
  while (*r) {
    if (*r < 0x80) { *w++ = *r++; continue; }
    if (r[0] == 0xE2 && r[1] == 0x80 && r[2]) {
      uint8_t c = r[2]; r += 3;
      *w++ = (c == 0x98 || c == 0x99) ? '\'' : ((c == 0x9C || c == 0x9D) ? '"' : ((c >= 0x90 && c <= 0x95) ? '-' : (c == 0xA6 ? '.' : ' ')));
      continue;
    }
    ++r; while ((*r & 0xC0) == 0x80) ++r;      // any other character: skip it
    *w++ = '?';
  }
  *w = 0;
}

// Word-wrapped text. Draws lines first..first+maxLines-1 and returns the total number of lines.
int wrapped(LGFX_Sprite* p, const char* s, int x, int y, int cols, int first, int maxLines) {
  int line = 0;
  while (*s) {
    while (*s == ' ') ++s;
    if (!*s) break;
    int n = 0, lastSpace = -1;
    while (s[n] && s[n] != '\n' && n < cols) { if (s[n] == ' ') lastSpace = n; ++n; }
    if (s[n] && s[n] != '\n' && s[n] != ' ' && lastSpace > 0) n = lastSpace;
    if (p && line >= first && line < first + maxLines) {
      char b[64]; int k = std::min(n, (int)sizeof b - 1); memcpy(b, s, k); b[k] = 0;
      p->drawString(b, x, y + (line - first) * kLineH);
    }
    s += n; if (*s == '\n') ++s;
    ++line;
  }
  return line;
}
}  // namespace

ButtonSpec MemoryScreen::button(Side side, int idx) const {
  bool sure = _confirmUntil > millis();
  if (_purgeMode) {
    if (side == Side::Left) return idx == 1 ? ButtonSpec{"+15 days"} : ButtonSpec{"-15 days"};
    return idx == 1 ? ButtonSpec{"back"} : ButtonSpec{sure ? "sure?" : "purge now"};
  }
  if (side == Side::Left) return idx == 1 ? ButtonSpec{"newer"} : ButtonSpec{"older"};
  return idx == 1 ? ButtonSpec{"purge"} : ButtonSpec{sure ? "sure?" : "del ete"};
}

void MemoryScreen::load() {
  if (!_item) _item = (Memory::Item*)heap_caps_malloc(sizeof(Memory::Item), MALLOC_CAP_SPIRAM);
  _have = _item && _count > 0 && Memory::browseItem(_index, *_item);
  if (_have) { plain(_item->title); plain(_item->text); }
  _scroll = 0; _dirty = true;
}

void MemoryScreen::onEnter() {
  _count = Memory::browseRefresh();
  if (_index >= _count) _index = 0;
  _purgeMode = false; _confirmUntil = 0;
  load();
}

void MemoryScreen::step(int delta) {
  if (_count == 0) return;
  _index = ((_index + delta) % _count + _count) % _count;
  _confirmUntil = 0;
  load();
}

void MemoryScreen::onButton(Side side, int idx) {
  const uint32_t now = millis();
  _dirty = true;
  if (_purgeMode) {
    if (side == Side::Left) { Settings::setMemoryDays(Settings::memoryDays() + (idx == 1 ? 15 : -15)); _confirmUntil = 0; return; }
    if (idx == 1) { _purgeMode = false; _confirmUntil = 0; return; }
    if (Memory::purgeable() == 0) { strcpy(_note, "nothing that old"); _noteUntil = now + 2500; return; }
    if (_confirmUntil > now) {
      int n = Memory::purge();
      snprintf(_note, sizeof _note, "purged %d conversations", n); _noteUntil = now + 3000;
      _confirmUntil = 0; _purgeMode = false;
      _count = Memory::browseRefresh(); if (_index >= _count) _index = 0;
      load();
    } else _confirmUntil = now + 3000;
    return;
  }
  if (side == Side::Left) { step(idx == 1 ? -1 : +1); return; }
  if (idx == 1) { _purgeMode = true; _confirmUntil = 0; return; }
  if (!_have) return;
  if (_confirmUntil > now) {
    bool ok = Memory::browseDelete(_index);
    strcpy(_note, ok ? "deleted" : "delete failed"); _noteUntil = now + 2000;
    _confirmUntil = 0;
    _count = Memory::browseRefresh(); if (_index >= _count) _index = _count ? _count - 1 : 0;
    load();
  } else _confirmUntil = now + 3000;
}

void MemoryScreen::onPanelDrag(int16_t, int16_t, int16_t dx, int16_t dy) {
  if (_purgeMode) return;
  _dragX += dx; _dragY += dy;
  if (abs(_dragX) > abs(_dragY)) {
    if (_dragX > 60) { step(+1); _dragX = _dragY = 0; }          // drag right = older, as in the Archive
    else if (_dragX < -60) { step(-1); _dragX = _dragY = 0; }
  } else if (abs(_dragY) >= kLineH) {
    int by = _dragY / kLineH; _dragY -= by * kLineH;
    int maxScroll = _lines > kTextLines ? _lines - kTextLines : 0;
    int s = _scroll - by; if (s < 0) s = 0; if (s > maxScroll) s = maxScroll;
    if (s != _scroll) { _scroll = s; _dirty = true; }
  }
}
void MemoryScreen::onPanelRelease(int16_t, int16_t, bool) { _dragX = _dragY = 0; }

void MemoryScreen::draw(LGFX_Sprite& p, uint32_t now) {
  if (_confirmUntil && now > _confirmUntil) { _confirmUntil = 0; _dirty = true; }
  if (_noteUntil && now > _noteUntil) { _noteUntil = 0; _dirty = true; }
  if (!_dirty) return;
  _dirty = false;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextDatum(top_left); p.setTextSize(1);
  char s[64];

  if (_purgeMode) {
    int n = Memory::purgeable();
    p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    p.drawString("Purge old conversations", 8, 8);
    p.drawString("Remove conversations older than", 8, 40);
    p.setTextSize(4); p.setTextColor(kAccent, TFT_BLACK);
    snprintf(s, sizeof s, "%d", Settings::memoryDays()); p.drawString(s, 8, 58);
    p.setTextSize(2); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK); p.drawString("days", 8 + 26 * (int)strlen(s), 72);
    p.setTextSize(2); p.setTextColor(n ? TFT_WHITE : TFT_DARKGREY, TFT_BLACK);
    snprintf(s, sizeof s, "%d to remove", n); p.drawString(s, 8, 116);
    p.setTextSize(1); p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    snprintf(s, sizeof s, "of %d items remembered", _count); p.drawString(s, 8, 140);
    p.setTextColor(TFT_DARKGREY, TFT_BLACK);
    p.drawString("Notes, places and the profile are", 8, 168);
    p.drawString("never purged. This cannot be undone.", 8, 180);
    if (_confirmUntil) { p.setTextColor(TFT_RED, TFT_BLACK); p.drawString("press purge again to confirm", 8, 212); }
  } else if (!_have) {
    p.setTextSize(2); p.setTextColor(TFT_DARKGREY, TFT_BLACK);
    p.drawString("nothing", 20, 90); p.drawString("remembered yet", 20, 112);
  } else {
    p.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    snprintf(s, sizeof s, "%d / %d   %s", _index + 1, _count, _item->note ? "kept for good" : "conversation");
    p.drawString(s, 4, 4);
    if (_item->note || _item->seconds <= 0) snprintf(s, sizeof s, "%.38s", _item->when);
    else snprintf(s, sizeof s, "%.28s, %d:%02d", _item->when, _item->seconds / 60, _item->seconds % 60);
    p.drawString(s, 4, 16);
    p.setTextSize(2); p.setTextColor(_item->note ? TFT_YELLOW : TFT_CYAN, TFT_BLACK);
    { char t[40]; strncpy(t, _item->title, 38); t[38] = 0;            // two lines of 19 at this size
      if (strlen(t) <= 19) p.drawString(t, 4, 32);
      else { int cut = 19; for (int i = 19; i > 8; --i) if (t[i] == ' ') { cut = i; break; }
             char a[24]; memcpy(a, t, cut); a[cut] = 0; p.drawString(a, 4, 32); p.drawString(t + cut + (t[cut] == ' '), 4, 50); } }
    p.setTextSize(1); p.setTextColor(TFT_WHITE, TFT_BLACK);
    _lines = wrapped(&p, _item->text, 4, kTextY, kCols, _scroll, kTextLines);
    if (_lines > kTextLines) {                                         // scroll bar
      int trackH = kTextLines * kLineH, barH = std::max(8, trackH * kTextLines / _lines);
      int barY = kTextY + (trackH - barH) * _scroll / (_lines - kTextLines);
      p.fillRect(237, barY, 2, barH, TFT_DARKGREY);
    }
    if (_confirmUntil) { p.setTextColor(TFT_RED, TFT_BLACK); p.drawString("press delete again to confirm", 4, 226); }
    else { p.setTextColor(TFT_DARKGREY, TFT_BLACK); p.drawString(_lines > kTextLines ? "drag: sideways browse, up/down read" : "drag left/right to browse", 4, 226); }
  }
  if (_noteUntil) { p.setTextColor(TFT_YELLOW, TFT_BLACK); p.drawString(_note, 4, 214); }
}