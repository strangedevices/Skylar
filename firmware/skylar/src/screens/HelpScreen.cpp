#include "HelpScreen.h"

// Lines starting with '#' are headings. Keep lines to 39 characters.
static const char* const kHelp[] = {
  "#SKYLAR HELP",
  "Drag to scroll, or use up / down.",
  "",
  "#GETTING ATTENTION",
  "Tap the middle of my face, or",
  "bring a hand close.",
  "Wait for SPEAK NOW, then say",
  "a command from normal distance.",
  "",
  "#TOUCH",
  "Head: swipe front to back = look up",
  "Head: swipe back, or hold = look down",
  "Face: touch away from the middle",
  "      to turn my head that way",
  "Side buttons: middle pair changes",
  "      screen, top and bottom belong",
  "      to the screen you are on",
  "",
  "#SAY HELLO",
  "hello skylar / hi skylar / hey skylar",
  "hello there",
  "",
  "#RECORD AND PLAY",
  "start recording / record this",
  "play the recording / play it back",
  "start an interview",
  "To stop a recording: tap my face or",
  "bring a hand close.",
  "",
  "#PICTURES",
  "take a photo / take a picture",
  "show the last photo",
  "",
  "#MOVING",
  "look at me",
  "look around / have a look around",
  "dance for me / lets dance",
  "start dancing / do a dance",
  "(tap or come close to stop a dance)",
  "The Dance page starts one by touch",
  "and sets the speed.",
  "tilt your head up / down",
  "look up a little / look down a little",
  "turn your head left / right",
  "look to the left / to the right",
  "",
  "#VOICE",
  "speak louder / speak up / volume up",
  "speak quieter / volume down",
  "stop talking",
  "be quiet / mute your voice",
  "(lock: silent, and ignores hands)",
  "you can speak now / talk to me again",
  "",
  "#SCREENS",
  "show your face / show the log",
  "open the camera / open the recorder",
  "open the archive / open the settings",
  "open the interview / the dance page",
  "show me help / what can you do",
  "explain yourself / help me please",
  "",
  "#TIME AND SLEEP",
  "what time is it",
  "go to sleep / good night skylar",
  "Asleep: tap, touch or come close",
  "to wake me.",
  "",
  "#INTERVIEW",
  "I photograph you, then count down 12",
  "seconds while you turn my body to",
  "face your guest. I photograph them,",
  "turn side on, look up and record in",
  "stereo: one microphone toward each",
  "of you. Until the recording starts",
  "only the STOP button cancels.",
  "",
  "#SETTINGS",
  "Volume and microphone gain sliders,",
  "the clock (tap a field, then + or -)",
  "and battery state.",
  "",
  "#ON MY OWN",
  "I look around when it is quiet, if I",
  "am on USB power or above half charge",
  "and nothing is close, and sometimes",
  "keep a photo of what I saw. On my",
  "face screen I notice things",
  "within about 20 cm and react when",
  "I am picked up or turned.",
};
static const int kHelpLines = sizeof(kHelp) / sizeof(kHelp[0]);

void HelpScreen::scrollBy(int lines) {
  int maxFirst = kHelpLines - kVisible; if (maxFirst < 0) maxFirst = 0;
  _first += lines; if (_first < 0) _first = 0; if (_first > maxFirst) _first = maxFirst;
  _dirty = true;
}
void HelpScreen::onButton(Side side, int idx) {
  if (side == Side::Right) scrollBy(idx == 1 ? -kVisible + 3 : kVisible - 3);
  else scrollBy(idx == 1 ? -10000 : 10000);
}
void HelpScreen::onPanelDrag(int16_t, int16_t, int16_t, int16_t dy) {
  _dragAcc += dy;
  while (_dragAcc >= kLineH) { scrollBy(-1); _dragAcc -= kLineH; }
  while (_dragAcc <= -kLineH) { scrollBy(1); _dragAcc += kLineH; }
}
void HelpScreen::draw(LGFX_Sprite& p, uint32_t) {
  if (!_dirty) return; _dirty = false;
  p.fillScreen(TFT_BLACK);
  p.setFont(&fonts::Font0); p.setTextSize(1); p.setTextDatum(top_left);
  for (int i = 0; i < kVisible; ++i) {
    int li = _first + i; if (li >= kHelpLines) break;
    const char* s = kHelp[li];
    if (s[0] == '#') { p.setTextColor(0x3E5F, TFT_BLACK); p.drawString(s + 1, 2, 2 + i * kLineH); }
    else { p.setTextColor(TFT_LIGHTGREY, TFT_BLACK); p.drawString(s, 2, 2 + i * kLineH); }
  }
  // scroll position
  int maxFirst = kHelpLines - kVisible; if (maxFirst < 1) maxFirst = 1;
  int y = 2 + (int)((long)_first * 214 / maxFirst);
  p.fillRect(237, y, 2, 20, TFT_DARKGREY);
}
