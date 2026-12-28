// The `sleep` and `alarm` commands. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_clock_priv.h"
#include "aka_clock_state.h"
#include "aka_console.h"
#include "aka_settings.h"

#define SLEEP_USAGE "usage: sleep [<min 1-180>|track|off]"
#define ALARM_USAGE "usage: alarm add <hh:mm> <days> <source> <vol> | list | off <n>"
#define LINE_BYTES 64

static void print_sleep(void)
{
    char line[LINE_BYTES];
    aka_clock_sleep_line(line, sizeof(line));
    printf("%s\n", line);
}

static esp_err_t cmd_sleep(int argc, char **argv)
{
    if (argc == 1) {
        print_sleep();
        return ESP_OK;
    }
    if (argc != 2) {
        return aka_console_fail(SLEEP_USAGE);
    }
    esp_err_t err = ESP_OK;
    int minutes = 0;
    if (strcmp(argv[1], "off") == 0) {
        aka_clock_sleep_cancel();
    } else if (strcmp(argv[1], "track") == 0) {
        err = aka_clock_sleep_track();
    } else if (aka_clock_parse_number(argv[1], 1, AKA_CLOCK_SLEEP_MAX_MIN, &minutes)) {
        err = aka_clock_sleep_minutes((uint32_t)minutes);
    } else {
        return aka_console_fail(SLEEP_USAGE);
    }
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return aka_console_fail("what plays has no end of track");
    }
    if (err != ESP_OK) {
        return aka_console_fail(aka_clock_status().ring != AKA_CLOCK_RING_OFF ? "an alarm rings"
                                                                              : "nothing plays");
    }
    print_sleep();
    return ESP_OK;
}

// "Tue 07:00" in local time.
static void format_when(time_t when, char *out, size_t size)
{
    struct tm at;
    if (when == 0 || localtime_r(&when, &at) == NULL || strftime(out, size, "%a %H:%M", &at) == 0) {
        snprintf(out, size, "none");
    }
}

// The console task only.
AKA_CLOCK_PSRAM static aka_clock_alarm_t alarm;

static void print_alarm(size_t index, const aka_clock_alarm_t *shown)
{
    char days[AKA_CLOCK_DAYS_TEXT_MAX];
    aka_clock_format_days(shown->days, days, sizeof(days));
    printf("alarm: n=%u %s %02u:%02u days=%s vol=%u source=%s\n", (unsigned)index + 1,
           shown->on ? "on" : "off", (unsigned)shown->hour, (unsigned)shown->minute, days,
           (unsigned)shown->volume, shown->source);
}

static esp_err_t list(void)
{
    const time_t now = aka_clock_port_time();
    time_t next = 0;
    size_t used = 0;
    for (size_t i = 0; i < AKA_CLOCK_ALARMS; i++) {
        if (aka_clock_alarm_get(i, &alarm) != ESP_OK || !alarm.used) {
            continue;
        }
        used++;
        print_alarm(i, &alarm);
        const time_t at = alarm.on && aka_clock_time_set(now) ? aka_clock_next_after(&alarm, now)
                                                              : 0;
        next = at != 0 && (next == 0 || at < next) ? at : next;
    }
    char when[LINE_BYTES];
    format_when(next, when, sizeof(when));
    if (used == 0) {
        printf("alarm: none set\n");
    }
    printf("alarm: next=%s time_set=%d\n", when, aka_clock_time_set(now));
    printf("alarm: needs power on\n");
    return ESP_OK;
}

// An empty slot, else one whose alarm is switched off.
static int free_slot(void)
{
    AKA_CLOCK_PSRAM static aka_clock_alarm_t slot; // `alarm` is being filled
    int off = -1;
    for (size_t i = 0; i < AKA_CLOCK_ALARMS; i++) {
        if (aka_clock_alarm_get(i, &slot) != ESP_OK) {
            continue;
        }
        if (!slot.used) {
            return (int)i;
        }
        off = !slot.on && off < 0 ? (int)i : off;
    }
    return off;
}

static esp_err_t add(char **argv)
{
    alarm = (aka_clock_alarm_t){.used = true, .on = true};
    int volume = 0;
    if (!aka_clock_parse_time(argv[0], &alarm.hour, &alarm.minute)) {
        return aka_console_fail("time must be hh:mm");
    }
    if (!aka_clock_parse_days(argv[1], &alarm.days)) {
        return aka_console_fail("days must be like mon,wed or mon-fri or daily");
    }
    if (!aka_clock_source_valid(argv[2])) {
        return aka_console_fail("source must be last, radio:<station> or /sdcard/...");
    }
    if (!aka_clock_parse_number(argv[3], 1, 100, &volume)) {
        return aka_console_fail("vol must be 1..100");
    }
    alarm.volume = (uint8_t)volume;
    snprintf(alarm.source, sizeof(alarm.source), "%s", argv[2]);
    const int slot = free_slot();
    if (slot < 0) {
        return aka_console_fail("%d alarms are set, switch one off first", AKA_CLOCK_ALARMS);
    }
    const esp_err_t err = aka_clock_alarm_set((size_t)slot, &alarm);
    if (err == ESP_ERR_INVALID_STATE) {
        return aka_console_fail("time not set");
    }
    if (err != ESP_OK) {
        return aka_console_fail("not saved: %s", esp_err_to_name(err));
    }
    print_alarm((size_t)slot, &alarm);
    char when[LINE_BYTES];
    format_when(aka_clock_next_after(&alarm, aka_clock_port_time()), when, sizeof(when));
    printf("alarm: next=%s\n", when);
    int32_t autooff = 0;
    if (aka_settings_get_int("autooff", &autooff) == ESP_OK && autooff > 0) {
        printf("alarm: auto-off is %d min, the alarm is lost if the player switches off\n",
               (int)autooff);
    }
    return ESP_OK;
}

static esp_err_t off(const char *text)
{
    int number = 0;
    if (!aka_clock_parse_number(text, 1, AKA_CLOCK_ALARMS, &number)
        || aka_clock_alarm_get((size_t)number - 1, &alarm) != ESP_OK || !alarm.used) {
        return aka_console_fail("no such alarm");
    }
    alarm.on = false;
    const esp_err_t err = aka_clock_alarm_set((size_t)number - 1, &alarm);
    if (err != ESP_OK) {
        return aka_console_fail("not saved: %s", esp_err_to_name(err));
    }
    printf("alarm: n=%d off\n", number);
    return ESP_OK;
}

static esp_err_t cmd_alarm(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "list") == 0) {
        return list();
    }
    if (argc == 3 && strcmp(argv[1], "off") == 0) {
        return off(argv[2]);
    }
    if (argc == 6 && strcmp(argv[1], "add") == 0) {
        return add(argv + 2);
    }
    return aka_console_fail(ALARM_USAGE);
}

AKA_CONSOLE_CMD(sleep, "sleep timer: <min>|track|off", cmd_sleep);
AKA_CONSOLE_CMD(alarm, "alarm clock: add, list, off", cmd_alarm);
