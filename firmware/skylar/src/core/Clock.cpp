#include "Clock.h"

namespace {
m5::rtc_datetime_t good{};       // zero-initialised: year 0 = never set
bool have = false;
uint32_t lastRead = 0, bad = 0;
int64_t goodSecs = 0; uint32_t goodAt = 0;        // the last accepted reading, and when it was taken
int64_t candSecs = 0; uint32_t candAt = 0; int candCount = 0;   // a reading that disagrees, waiting to be confirmed

bool plausible(const m5::rtc_datetime_t& d) {
  return d.date.year >= 2024 && d.date.year <= 2099 && d.date.month >= 1 && d.date.month <= 12 &&
         d.date.date >= 1 && d.date.date <= 31 && d.time.hours >= 0 && d.time.hours <= 23 &&
         d.time.minutes >= 0 && d.time.minutes <= 59 && d.time.seconds >= 0 && d.time.seconds <= 59;
}
// Seconds since 1970 for a civil date and time (no time zone: only differences matter here).
int64_t secsOf(const m5::rtc_datetime_t& d) {
  int y = d.date.year, m = d.date.month;
  y -= m <= 2;
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d.date.date - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
  return days * 86400 + d.time.hours * 3600 + d.time.minutes * 60 + d.time.seconds;
}
void accept(const m5::rtc_datetime_t& d, int64_t s, uint32_t ms) { good = d; goodSecs = s; goodAt = ms; have = true; candCount = 0; }
}  // namespace

// A plausible range is not enough. The internal I2C bus misreads a bit now and
// then, and a wrong bit in the year or the day is still a valid date: over two
// weeks the card collected log files, photos and a conversation dated 2027.
// A reading is taken only if it agrees with the last good one plus the time
// that has passed since (by millis). One that does not is held back until two
// more readings agree with it, which a real change of the clock will do and a
// glitch will not.
m5::rtc_datetime_t Clock::now() {
  uint32_t ms = millis();
  if (lastRead && ms - lastRead < 250) return good;
  lastRead = ms ? ms : 1;
  m5::rtc_datetime_t d;
  if (!M5.Rtc.getDateTime(&d) || !plausible(d)) { if (have) ++bad; return good; }   // before the clock is set, an unset RTC is not an error
  int64_t s = secsOf(d);
  if (have) {
    int64_t expected = goodSecs + (int64_t)((ms - goodAt) / 1000);
    if (llabs(s - expected) <= 3) { accept(d, s, ms); return good; }
  }
  // Disagrees with what we believe (or nothing is believed yet): the same story three times running is taken.
  if (candCount && llabs(s - (candSecs + (int64_t)((ms - candAt) / 1000))) <= 3) ++candCount; else candCount = 1;
  candSecs = s; candAt = ms;
  if (candCount >= 3) accept(d, s, ms);
  else if (have) ++bad;
  return good;
}

bool Clock::isSet() { now(); return have; }
uint32_t Clock::rejected() { return bad; }

void Clock::set(const m5::rtc_datetime_t& dt) {
  M5.Rtc.setDateTime(dt);
  good = dt; have = true; lastRead = millis();
  goodSecs = secsOf(dt); goodAt = lastRead; candCount = 0;
}
