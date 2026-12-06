// Web: a control page served by Skylar itself, for the jobs that are awkward
// on a 2" screen: the archive, the memory, the profile.
//
//   GET  /skylar?id=<token>   the page (one file, no outside scripts or fonts)
//   POST /api                 form fields: id=<token>, op=<name>, and the op's own fields; answers JSON
//   GET  /file?id=<token>&p=<path>   a photo, recording or transcript from the card
//
// The token is 16 random hex digits made at each start-up. Anyone who has the
// address (it is shown as a QR code on the Network page) can use the page
// until Skylar restarts; anyone without it gets nothing. Plain HTTP on the
// local network: it is not for use on a network you do not trust.
//
// The same operations are reachable over the USB cable (serial "W:<op>&k=v")
// so the page also works through scripts/web.ps1 with no network at all.
#pragma once
#include <Arduino.h>

class Shell;

namespace Web {
void begin(Shell* shell);          // makes the token; the server starts once Wi-Fi is up
void update(uint32_t nowMs);       // main loop: serves at most one request a pass
const char* token();
const char* url();                 // "http://<address>/skylar?id=<token>", "" when not on a network
// One operation, as the page would ask for it: fields as "op=...&name=value" (URL-encoded). Returns JSON.
String api(const String& query);
}
