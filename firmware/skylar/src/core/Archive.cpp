#include "Archive.h"
#include <SD.h>
#include <algorithm>
#include "Log.h"

namespace {
std::vector<Archive::Item> list;       // the index in use
std::vector<Archive::Item> building;   // the one being read
bool valid = false;
uint32_t scanMs = 0, rev = 1;

// The read in progress: one directory entry is one step.
enum class Phase { Idle, Images, Days, Sessions, Grabs };
Phase phase = Phase::Idle;
File dImages, dRoot, dDay, dSession;
char dayName[24] = "", dayPath[64] = "";
Archive::Item cur{};
uint32_t startedAt = 0, workMs = 0;

void labelFor(const char* day, const char* tm, char* out, size_t n) {
  // day "2026-11-16" + tm "140305" -> "2026-11-16 14:03:05"; undated "upNNNNNN" kept as is
  if (strlen(tm) == 6 && isdigit(tm[0])) snprintf(out, n, "%s %c%c:%c%c:%c%c", day, tm[0], tm[1], tm[2], tm[3], tm[4], tm[5]);
  else snprintf(out, n, "%s %s", day, tm);
}
const char* baseName(const char* nm) { const char* s = strrchr(nm, '/'); return s ? s + 1 : nm; }

// Newest first: paths sort chronologically within each kind; recordings come before images.
bool newer(const Archive::Item& a, const Archive::Item& b) {
  if (a.kind != b.kind) return a.kind == Archive::Kind::Recording;
  return strcmp(a.path, b.path) > 0;
}

void finish() {
  std::sort(building.begin(), building.end(), newer);
  list.swap(building);
  building.clear(); building.shrink_to_fit();
  valid = true; ++rev;
  scanMs = millis() - startedAt; if (!scanMs) scanMs = 1;
  phase = Phase::Idle;
  LOGF("archive: %d items (read over %lu ms, %lu ms of work)", (int)list.size(), (unsigned long)scanMs, (unsigned long)workMs);
}

// One step. Returns false when the read is complete.
bool step() {
  switch (phase) {
    case Phase::Images: {
      File f = dImages ? dImages.openNextFile() : File();
      if (!f) {
        if (dImages) dImages.close();
        dRoot = SD.open("/skylar/recordings");
        if (!dRoot) { finish(); return false; }
        phase = Phase::Days;
        return true;
      }
      if (f.isDirectory()) return true;
      const char* nm = baseName(f.name()); size_t ln = strlen(nm);
      if (ln < 5 || strcasecmp(nm + ln - 4, ".jpg") != 0) return true;
      Archive::Item it{}; it.kind = Archive::Kind::Image;
      snprintf(it.path, sizeof it.path, "/skylar/images/%s", nm);
      snprintf(it.label, sizeof it.label, "image %s", nm);
      it.bytes = f.size();
      building.push_back(it);
      return true;
    }
    case Phase::Days: {
      File day = dRoot.openNextFile();
      if (!day) { dRoot.close(); finish(); return false; }
      if (!day.isDirectory()) return true;
      strncpy(dayName, baseName(day.name()), sizeof dayName - 1); dayName[sizeof dayName - 1] = 0;
      snprintf(dayPath, sizeof dayPath, "/skylar/recordings/%s", dayName);
      dDay = SD.open(dayPath);
      if (dDay) phase = Phase::Sessions;
      return true;
    }
    case Phase::Sessions: {
      File s = dDay.openNextFile();
      if (!s) { dDay.close(); phase = Phase::Days; return true; }
      if (!s.isDirectory()) return true;
      cur = Archive::Item{}; cur.kind = Archive::Kind::Recording; cur.channels = 1;
      const char* nm = baseName(s.name());
      snprintf(cur.path, sizeof cur.path, "%s/%s", dayPath, nm);
      labelFor(dayName, nm, cur.label, sizeof cur.label);
      char wav[128]; snprintf(wav, sizeof wav, "%s/audio.wav", cur.path);
      File w = SD.open(wav, FILE_READ);
      if (w) { cur.bytes = w.size(); uint8_t hd[24]; if (w.read(hd, 24) == 24 && hd[22] == 2) cur.channels = 2; w.close(); }
      dSession = SD.open(cur.path);
      if (dSession) phase = Phase::Grabs; else building.push_back(cur);
      return true;
    }
    case Phase::Grabs: {
      File f = dSession.openNextFile();
      if (!f) { dSession.close(); building.push_back(cur); phase = Phase::Sessions; return true; }
      if (!f.isDirectory() && strstr(f.name(), "grab_")) ++cur.grabs;
      return true;
    }
    default: return false;
  }
}

void insertSorted(const Archive::Item& it) {
  for (auto& have : list) if (!strcmp(have.path, it.path)) { have = it; ++rev; return; }     // made again: replace
  list.insert(std::upper_bound(list.begin(), list.end(), it, newer), it);
  ++rev;
}

void removeDir(const char* path) {
  File d = SD.open(path); if (!d) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    char p[160]; snprintf(p, sizeof p, "%s/%s", path, baseName(f.name()));
    if (f.isDirectory()) removeDir(p); else SD.remove(p);
  }
  d.close();
  SD.rmdir(path);
}
}  // namespace

void Archive::refresh() {
  if (phase != Phase::Idle) return;
  building.clear();
  startedAt = millis(); workMs = 0;
  dImages = SD.open("/skylar/images");
  phase = Phase::Images;
}

void Archive::update(uint32_t, bool allowed) {
  if (phase == Phase::Idle || !allowed) return;
  // A few milliseconds a pass: the face keeps its frame rate and the touch screen stays live.
  uint32_t t0 = millis();
  while (millis() - t0 < 6 && step()) {}
  workMs += millis() - t0;
}

void Archive::rescan() {
  refresh();
  while (phase != Phase::Idle && step()) {}
}

bool Archive::ready() { return valid; }
bool Archive::scanning() { return phase != Phase::Idle; }
int Archive::found() { return (int)building.size(); }
uint32_t Archive::revision() { return rev; }
const std::vector<Archive::Item>& Archive::items() { return list; }
uint32_t Archive::lastScanMs() { return valid ? scanMs : 0; }

// New things are put straight into the index: no read of the card is needed to see them.
// While a read is in progress it will find them itself.
void Archive::added(const char* path, uint32_t bytes) {
  if (!valid) return;
  Item it{}; it.kind = Kind::Image;
  strncpy(it.path, path, sizeof it.path - 1);
  snprintf(it.label, sizeof it.label, "image %s", baseName(path));
  it.bytes = bytes;
  insertSorted(it);
}
void Archive::addedRecording(const char* session, uint32_t wavBytes, int channels, int grabs) {
  if (!valid) return;
  Item it{}; it.kind = Kind::Recording;
  strncpy(it.path, session, sizeof it.path - 1);
  // ".../recordings/<day>/<time>"
  const char* tm = baseName(session);
  char parent[96]; strncpy(parent, session, sizeof parent - 1); parent[sizeof parent - 1] = 0;
  char* cut = strrchr(parent, '/'); if (cut) *cut = 0;
  labelFor(baseName(parent), tm, it.label, sizeof it.label);
  it.bytes = wavBytes; it.channels = channels == 2 ? 2 : 1; it.grabs = grabs;
  insertSorted(it);
}

bool Archive::remove(int index) {
  if (index < 0 || index >= (int)list.size()) return false;
  const Item& it = list[index];
  bool ok;
  if (it.kind == Kind::Image) ok = SD.remove(it.path);
  else { removeDir(it.path); ok = !SD.exists(it.path); }
  LOGF("archive: delete %s %s", it.path, ok ? "ok" : "FAILED");
  if (ok) {
    // A read in progress may already have seen it: take it out of that list too.
    for (size_t i = 0; i < building.size(); ++i) if (!strcmp(building[i].path, it.path)) { building.erase(building.begin() + i); break; }
    list.erase(list.begin() + index); ++rev;
  }
  return ok;
}
