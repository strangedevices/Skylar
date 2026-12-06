// Face screen: the Skylar Oni face. Eyes look toward a target, blink, and the
// mouth opens with a "speaking" level. Expression is a small enum for now.
#pragma once
#include "../ui/Screen.h"

enum class Expression { Neutral, Happy, Curious, Thinking, Sleepy, Alert, Asleep };

class FaceScreen : public Screen {
 public:
  const char* name() const override { return "Face"; }
  ButtonSpec button(Side side, int idx) const override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
  void onPanelRelease(int16_t x, int16_t y, bool wasClick) override;

  void lookAt(float nx, float ny);         // -1..1, where the eyes point
  void setExpression(Expression e, uint32_t holdMs = 0);
  void setSpeaking(float level) { _speak = level; }
  void setInterest(float v) { _interest = v; }   // 0..1 from proximity: eyes widen, pupils dilate
  void setBase(Expression e) { _base = e; if (!_exprUntil) _expr = e; }   // resting expression
  void attention();                        // tap on top sensor or centre
  void setListening(int state, float level) { _listenState = state; _listenLevel = level; }   // 0 off, 1 settling, 2 speak now, 3 close talk and nobody close
  bool muted() const { return _muted; }
  void toggleMute() { _muted = !_muted; }
  void setMuted(bool m) { _muted = m; }
  bool takeSleepRequest() { bool t = _sleepReq; _sleepReq = false; return t; }   // sleep button
  bool takeSnapRequest() { bool t = _snapReq; _snapReq = false; return t; }      // snap button
  bool takeTalkRequest() { bool t = _talkReq; _talkReq = false; return t; }      // talk / end button
  bool takeCentreTap() { bool t = _centreTap; _centreTap = false; return t; }   // main turns this into attention

 private:
  float _lookX = 0, _lookY = 0, _curX = 0, _curY = 0;
  float _speak = 0;
  Expression _expr = Expression::Neutral, _base = Expression::Neutral;
  uint32_t _exprUntil = 0;
  uint32_t _nextBlink = 0, _blinkStart = 0;
  bool _muted = false;
  uint32_t _lastWander = 0;
  float _interest = 0;
  bool _centreTap = false, _sleepReq = false, _snapReq = false, _talkReq = false;
  int _listenState = 0; float _listenLevel = 0;
};
