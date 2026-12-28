// Times, days, sources and the stored form of an alarm. Plain C, tested on the
// host.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_clock_priv.h"

#define DAYS_IN_WEEK 7
#define HOUR_MAX 23
#define MINUTE_MAX 59
#define NUMBER_DIGITS_MAX 4
#define RECORD_FIELDS 4 // before the source

static const char *const DAY_NAMES[DAYS_IN_WEEK] = {"sun", "mon", "tue", "wed",
                                                    "thu", "fri", "sat"};

bool aka_clock_parse_number(const char *text, int min, int max, int *out)
{
    const size_t length = text != NULL ? strlen(text) : 0;
    if (length == 0 || length > NUMBER_DIGITS_MAX || strspn(text, "0123456789") != length) {
        return false;
    }
    const int value = atoi(text);
    if (value < min || value > max) {
        return false;
    }
    *out = value;
    return true;
}

bool aka_clock_parse_time(const char *text, uint8_t *hour, uint8_t *minute)
{
    const char *colon = text != NULL ? strchr(text, ':') : NULL;
    if (colon == NULL || colon - text < 1 || colon - text > 2 || strlen(colon + 1) != 2) {
        return false;
    }
    char hours[3] = {0};
    memcpy(hours, text, (size_t)(colon - text));
    int h = 0;
    int m = 0;
    if (!aka_clock_parse_number(hours, 0, HOUR_MAX, &h)
        || !aka_clock_parse_number(colon + 1, 0, MINUTE_MAX, &m)) {
        return false;
    }
    *hour = (uint8_t)h;
    *minute = (uint8_t)m;
    return true;
}

// The day named at `text`, or -1.
static int day_at(const char *text)
{
    for (int day = 0; day < DAYS_IN_WEEK; day++) {
        if (strncmp(text, DAY_NAMES[day], 3) == 0) {
            return day;
        }
    }
    return -1;
}

bool aka_clock_parse_days(const char *text, uint8_t *days)
{
    if (text == NULL) {
        return false;
    }
    if (strcmp(text, "daily") == 0) {
        *days = AKA_CLOCK_ALL_DAYS;
        return true;
    }
    uint8_t found = 0;
    for (const char *at = text;;) {
        const int first = day_at(at);
        if (first < 0) {
            return false;
        }
        at += 3;
        int last = first;
        if (*at == '-') {
            last = day_at(at + 1);
            if (last < 0) {
                return false;
            }
            at += 4;
        }
        // A range may run over the end of the week: fri-mon.
        for (int day = first;; day = (day + 1) % DAYS_IN_WEEK) {
            found |= (uint8_t)(1u << day);
            if (day == last) {
                break;
            }
        }
        if (*at == '\0') {
            break;
        }
        if (*at++ != ',') {
            return false;
        }
    }
    *days = found;
    return true;
}

// Monday first, as it is read.
void aka_clock_format_days(uint8_t days, char *out, size_t size)
{
    if ((days & AKA_CLOCK_ALL_DAYS) == AKA_CLOCK_ALL_DAYS) {
        snprintf(out, size, "daily");
        return;
    }
    size_t used = 0;
    if (size > 0) {
        out[0] = '\0';
    }
    for (int i = 1; i <= DAYS_IN_WEEK; i++) {
        const int day = i % DAYS_IN_WEEK;
        if ((days & (1u << day)) != 0 && used < size) {
            const int n = snprintf(out + used, size - used, "%s%s", used > 0 ? "," : "",
                                   DAY_NAMES[day]);
            used += n > 0 ? (size_t)n : 0;
        }
    }
}

bool aka_clock_source_valid(const char *source)
{
    if (source == NULL || strlen(source) >= AKA_CLOCK_SOURCE_MAX) {
        return false;
    }
    if (strcmp(source, AKA_CLOCK_SOURCE_LAST) == 0) {
        return true;
    }
    const size_t radio = strlen(AKA_CLOCK_RADIO_PREFIX);
    if (strncmp(source, AKA_CLOCK_RADIO_PREFIX, radio) == 0) {
        return source[radio] != '\0';
    }
    return strncmp(source, "/sdcard/", 8) == 0 && source[8] != '\0'
           && strstr(source, "/../") == NULL;
}

// The next field up to ';' into `out`; NULL if there is none.
static const char *field(const char *at, char *out, size_t size)
{
    const char *end = strchr(at, ';');
    if (end == NULL || (size_t)(end - at) >= size) {
        return NULL;
    }
    memcpy(out, at, (size_t)(end - at));
    out[end - at] = '\0';
    return end + 1;
}

// "on;hh:mm;days;volume;source", the days as their bits.
bool aka_clock_decode(const char *record, aka_clock_alarm_t *out)
{
    *out = (aka_clock_alarm_t){0};
    char text[RECORD_FIELDS][8] = {{0}};
    const char *at = record;
    for (int i = 0; at != NULL && i < RECORD_FIELDS; i++) {
        at = field(at, text[i], sizeof(text[i]));
    }
    if (at == NULL || !aka_clock_source_valid(at)) {
        return false;
    }
    int on = 0;
    int days = 0;
    int volume = 0;
    uint8_t hour = 0;
    uint8_t minute = 0;
    if (!aka_clock_parse_number(text[0], 0, 1, &on)
        || !aka_clock_parse_time(text[1], &hour, &minute)
        || !aka_clock_parse_number(text[2], 1, AKA_CLOCK_ALL_DAYS, &days)
        || !aka_clock_parse_number(text[3], 1, 100, &volume)) {
        return false;
    }
    *out = (aka_clock_alarm_t){.used = true,
                               .on = on != 0,
                               .hour = hour,
                               .minute = minute,
                               .days = (uint8_t)days,
                               .volume = (uint8_t)volume};
    snprintf(out->source, sizeof(out->source), "%s", at);
    return true;
}

bool aka_clock_encode(const aka_clock_alarm_t *alarm, char *out, size_t size)
{
    if (!alarm->used) {
        if (size == 0) {
            return false;
        }
        out[0] = '\0';
        return true;
    }
    const int length = snprintf(out, size, "%d;%02u:%02u;%u;%u;%s", alarm->on ? 1 : 0,
                                (unsigned)alarm->hour, (unsigned)alarm->minute,
                                (unsigned)alarm->days, (unsigned)alarm->volume, alarm->source);
    return length >= 0 && (size_t)length < size;
}
