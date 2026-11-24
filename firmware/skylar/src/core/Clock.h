// Clock: a validated view of the RTC. The internal I2C bus occasionally returns
// a corrupt read (also seen on the proximity sensor), which showed up as the
// clock flashing back to "not set". Implausible reads are rejected and the last
// good value is kept.
#pragma once
#include <M5Unified.h>

namespace Clock {
m5::rtc_datetime_t now();     // last good reading; year is 0 if the clock has never been set
bool isSet();
void set(const m5::rtc_datetime_t& dt);
uint32_t rejected();          // corrupt reads seen so far
}
