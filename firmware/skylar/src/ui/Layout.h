// Screen geometry for the 320x240 landscape display (see docs/spec.md section 4).
#pragma once
#include <cstdint>

namespace layout {
constexpr int16_t kScreenW = 320;
constexpr int16_t kScreenH = 240;
constexpr int16_t kBorder = 1;
constexpr int16_t kColW = 39;          // side button columns
constexpr int16_t kPanelW = 240;       // centre panel
constexpr int16_t kPanelH = 238;
constexpr int16_t kLeftColX = kBorder;                 // 1..39
constexpr int16_t kPanelX = kBorder + kColW;           // 40..279
constexpr int16_t kRightColX = kPanelX + kPanelW;      // 280..318
constexpr int16_t kPanelY = kBorder;                   // 1..238
constexpr int16_t kButtonCount = 3;
// Buttons are 79, 79 and 80 px tall and fill the 238 px column.
inline int16_t buttonY(int idx) { return kPanelY + idx * 79; }
inline int16_t buttonH(int idx) { return idx == 2 ? 80 : 79; }
}  // namespace layout
