#include "Archive.h"
#include <SD.h>
#include <algorithm>
#include "Log.h"

namespace {
std::vector<Archive::Item> list;
uint32_t scanMs = 0;

void labelFor(const char* day, const char* tm, char* out, size_t n) {
  // day "2026-11-16" + tm "140305" -> "2026-11-16 14:03:05"; undated "upNNNNNN" kept as is
  if (strlen(tm) == 6 && isdigit(tm[0])) snprintf(out, n, "%s %c%c:%c%c:%c%c", day, tm[0], tm[1], tm[2], tm[3], tm[4], tm[5]);
  else snprintf(out, n, "%s %s", day, tm);
}

void scanImages() {
  File d = SD.open("/skylar/images"); if (!d) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (f.isDirectory()) continue;
    const char* nm = f.name(); size_t ln = strlen(nm);
    if (ln < 5 || strcasecmp(nm + ln - 4, ".jpg") != 0) continue;
    Archive::Item it{}; it.kind = Archive::Kind::Image;
    snprintf(it.path, sizeof it.path, "/skylar/images/%s", nm);
    snprintf(it.label, sizeof it.label, "image %s", nm);
    it.bytes = f.size(); it.grabs = 0;
    list.push_back(it);
  }
  d.close();
}

void scanRecordings() {
  File root = SD.open("/skylar/recordings"); if (!root) return;
  for (File day = root.openNextFile(); day; day = root.openNextFile()) {
    if (!day.isDirectory()) continue;
    char dayPath[64]; snprintf(dayPath, sizeof dayPath, "/skylar/recordings/%s", day.name());
    File dd = SD.open(dayPath);
    for (File s = dd.openNextFile(); s; s = dd.openNextFile()) {
      if (!s.isDirectory()) continue;
      Archive::Item it{}; it.kind = Archive::Kind::Recording;
      snprintf(it.path, sizeof it.path, "%s/%s", dayPath, s.name());
      labelFor(day.name(), s.name(), it.label, sizeof it.label);
      char wav[128]; snprintf(wav, sizeof wav, "%s/audio.wav", it.path);
      File w = SD.open(wav, FILE_READ); it.bytes = w ? w.size() : 0; it.channels = 1;
      if (w) { uint8_t hd[24]; if (w.read(hd, 24) == 24 && hd[22] == 2) it.channels = 2; w.close(); }
      File sd = SD.open(it.path); int g = 0;
      for (File f = sd.openNextFile(); f; f = sd.openNextFile()) if (!f.isDirectory() && strstr(f.name(), "grab_")) ++g;
      sd.close();
      it.grabs = g;
      list.push_back(it);
    }
    dd.close();
  }
  root.close();
}

void removeDir(const char* path) {
  File d = SD.open(path); if (!d) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    char p[160]; snprintf(p, sizeof p, "%s/%s", path, f.name());
    if (f.isDirectory()) removeDir(p); else SD.remove(p);
  }
  d.close();
  SD.rmdir(path);
}
}  // namespace

void Archive::rescan() {
  uint32_t t0 = millis();
  list.clear();
  scanImages();
  scanRecordings();
  // Newest first: paths sort chronologically within each kind; images use millis names,
  // recordings use day/time. Sort by path descending keeps sessions in order; images
  // are placed after recordings of the same scan so both groups read newest first.
  std::sort(list.begin(), list.end(), [](const Item& a, const Item& b) {
    if (a.kind != b.kind) return a.kind == Kind::Recording;
    return strcmp(a.path, b.path) > 0;
  });
  scanMs = millis() - t0;
  LOGF("archive: %d items in %lu ms", (int)list.size(), (unsigned long)scanMs);
}

const std::vector<Archive::Item>& Archive::items() { return list; }
uint32_t Archive::lastScanMs() { return scanMs; }

bool Archive::remove(int index) {
  if (index < 0 || index >= (int)list.size()) return false;
  const Item& it = list[index];
  bool ok;
  if (it.kind == Kind::Image) ok = SD.remove(it.path);
  else { removeDir(it.path); ok = !SD.exists(it.path); }
  LOGF("archive: delete %s %s", it.path, ok ? "ok" : "FAILED");
  if (ok) list.erase(list.begin() + index);
  return ok;
}
