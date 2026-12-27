// When an alarm is next due, in local time. The time zone and its daylight
// saving come from TZ through localtime_r and mktime. Plain C, tested on the
// host.
#include "aka_clock_priv.h"

#define DAYS_AHEAD 8 // today, and the same weekday a week on

bool aka_clock_time_set(time_t now)
{
    return now >= (time_t)AKA_CLOCK_EPOCH_MIN;
}

time_t aka_clock_next_after(const aka_clock_alarm_t *alarm, time_t now)
{
    struct tm today;
    if (localtime_r(&now, &today) == NULL) {
        return 0;
    }
    for (int ahead = 0; ahead < DAYS_AHEAD; ahead++) {
        // Noon of that day says which weekday it is, whatever the clocks do.
        struct tm noon = today;
        noon.tm_mday += ahead;
        noon.tm_hour = 12;
        noon.tm_min = 0;
        noon.tm_sec = 0;
        noon.tm_isdst = -1;
        if (mktime(&noon) == (time_t)-1 || (alarm->days & (1u << noon.tm_wday)) == 0) {
            continue;
        }
        // A time that the spring change skips is moved on by mktime.
        struct tm at = noon;
        at.tm_hour = alarm->hour;
        at.tm_min = alarm->minute;
        at.tm_isdst = -1;
        const time_t when = mktime(&at);
        if (when != (time_t)-1 && when > now) {
            return when;
        }
    }
    return 0;
}
