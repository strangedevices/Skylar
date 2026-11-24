#include "Clock.h"

namespace {
m5::rtc_datetime_t good{};       // zero-initialised: year 0 = never set
bool have = false;
uint32_t lastRead = 0, bad = 0;

bool plausible(const m5::rtc_datetime_t& d) {
  return d.date.year >= 2024 && d.date.year <= 2099 && d.date.month >= 1 && d.date.month <= 12 &&
         d.date.date >= 1 && d.date.date <= 31 && d.time.hours >= 0 && d.time.hours <= 23 &&
         d.time.minutes >= 0 && d.time.minutes <= 59 && d.time.seconds >= 0 && d.time.seconds <= 59;
}
}  // namespace

m5::rtc_datetime_t Clock::now() {
  uint32_t ms = millis();
  if (lastRead && ms - lastRead < 250) return good;
  lastRead = ms ? ms : 1;
  m5::rtc_datetime_t d;
  if (M5.Rtc.getDateTime(&d) && plausible(d)) {
    // A set clock never jumps backwards by years: one more guard against a bad-but-plausible read.
    if (!have || abs(d.date.year - good.date.year) <= 1) { good = d; have = true; }
    else ++bad;
  } else if (have) ++bad;       // before the clock is set, an unset RTC is not an error
  return good;
}

bool Clock::isSet() { now(); return have; }
uint32_t Clock::rejected() { return bad; }

void Clock::set(const m5::rtc_datetime_t& dt) {
  M5.Rtc.setDateTime(dt);
  good = dt; have = true; lastRead = millis();
}
