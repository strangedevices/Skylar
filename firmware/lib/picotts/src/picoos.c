// Thin wrapper for pico/lib/picoos.c.
// Upstream esp-picotts compiles this file with -Dpicoos_quick_exp=picoos_quick_nope:
// the original quick_exp relies on a double-layout trick that fails on Xtensa, so
// the real picoos_quick_exp is provided by esp_picotts.c instead.
#define picoos_quick_exp picoos_quick_nope
#include "../../../third_party/esp-picotts/pico/lib/picoos.c"
