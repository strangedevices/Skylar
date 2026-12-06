// Network page: Wi-Fi state, what Skylar is connected to, and the tier it is in.
// Networks and keys come from /skylar.json on the card; nothing secret is shown.
#pragma once
#include "../ui/Screen.h"

class NetworkScreen : public Screen {
 public:
  const char* name() const override { return "Network"; }
  ButtonSpec button(Side side, int idx) const override;
  void draw(LGFX_Sprite& p, uint32_t nowMs) override;
  void onButton(Side side, int idx) override;
 private:
  uint32_t _lastDraw = 0;
  bool _qr = false;                 // showing the web app's address as a code
};
