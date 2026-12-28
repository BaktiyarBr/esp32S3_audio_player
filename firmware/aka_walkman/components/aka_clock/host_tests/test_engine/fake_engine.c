#include "fake_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEP_MS 500u

fake_t fake;

// As on the board, time passes between two looks at the clock within one tick.
uint64_t aka_clock_port_now_ms(void) { return fake.now_ms + fake.reads++; }
time_t aka_clock_port_time(void) { return fake.boot_wall + (time_t)(fake.now_ms / 1000); }

bool aka_clock_port_alarm(size_t index, aka_clock_alarm_t *out)
{
    *out = fake.alarms[index];
    return fake.alarms[index].used;
}

bool aka_clock_port_sleep_power_off(void) { return fake.power_off_setting; }
int aka_clock_port_volume(void) { return fake.volume; }

bool aka_clock_port_set_volume(int volume)
{
    if (fake.player.state == AKA_CLOCK_PLAYING && volume > fake.loudest) {
        fake.loudest = volume; // louder on something that sounds
    }
    fake.volume = volume;
    return true;
}

int aka_clock_port_start_volume(void) { return fake.start_volume; }
int aka_clock_port_headphones(void) { return fake.plug; }
void aka_clock_port_player(aka_clock_player_t *out) { *out = fake.player; }
uint64_t aka_clock_port_frames(void) { return fake.frames; }

bool aka_clock_port_pause(void)
{
    fake.pauses++;
    if (fake.unpausable) {
        return false;
    }
    if (fake.player.state == AKA_CLOCK_PLAYING) {
        fake.player.state = AKA_CLOCK_PAUSED;
    }
    return true;
}

void aka_clock_port_silence(bool leave)
{
    fake.silences++;
    fake.leaves += leave ? 1 : 0;
    fake.player.state = AKA_CLOCK_STOPPED;
}

bool aka_clock_port_ready(const char *source)
{
    (void)source;
    return fake.ready;
}

void aka_clock_port_dac_up(void) { fake.dac_ups++; }

static bool begins(const char *text, const char *start)
{
    return start != NULL && strncmp(text, start, strlen(start)) == 0;
}

esp_err_t aka_clock_port_start(const char *source)
{
    if (fake.starts < FAKE_STARTS_MAX) {
        snprintf(fake.started[fake.starts], sizeof(fake.started[0]), "%.63s", source);
        fake.volume_at_start[fake.starts] = fake.volume;
    }
    fake.starts++;
    if (begins(source, fake.failing)) {
        return ESP_ERR_NOT_FOUND;
    }
    fake.held = false;
    fake.player.state = begins(source, fake.silent) ? AKA_CLOCK_STOPPED : AKA_CLOCK_PLAYING;
    return ESP_OK;
}

void aka_clock_port_hold_awake(bool on) { fake.awake = on; }

void aka_clock_port_wifi(bool on)
{
    fake.wifi_ups += on && !fake.wifi ? 1 : 0;
    fake.wifi = on;
}

void aka_clock_port_power_off(void) { fake.power_offs++; }
void aka_clock_port_toast(const char *text) { snprintf(fake.toast, sizeof(fake.toast), "%s", text); }
void aka_clock_port_show_ring(bool shown) { fake.ring_shows += shown ? 1 : 0; }

time_t fake_at(const char *wall)
{
    struct tm at = {.tm_isdst = -1};
    if (sscanf(wall, "%d-%d-%d %d:%d:%d", &at.tm_year, &at.tm_mon, &at.tm_mday, &at.tm_hour,
               &at.tm_min, &at.tm_sec) != 6) {
        abort();
    }
    at.tm_year -= 1900;
    at.tm_mon -= 1;
    return mktime(&at);
}

void fake_start(const char *zone, const char *wall)
{
    setenv("TZ", zone, 1);
    tzset();
    fake = (fake_t){.now_ms = 1000,
                    .volume = 45,
                    .start_volume = 30,
                    .plug = 1,
                    .ready = true};
    fake.boot_wall = fake_at(wall) - 1;
    aka_clock_core_reset();
    aka_clock_core_tick();
}

static void step(void)
{
    fake.now_ms += STEP_MS;
    fake.reads = 0;
    if (fake.player.state == AKA_CLOCK_PLAYING) {
        fake.frames += fake.held ? 0 : 24000;
        fake.player.position_ms += STEP_MS;
        fake.loudest = fake.volume > fake.loudest ? fake.volume : fake.loudest;
    }
    aka_clock_core_tick();
}

void fake_run_ms(uint64_t ms)
{
    for (uint64_t passed = 0; passed < ms; passed += STEP_MS) {
        step();
    }
}

void fake_alarm(int slot, const char *time, const char *days, const char *source, int volume)
{
    aka_clock_alarm_t *alarm = &fake.alarms[slot];
    *alarm = (aka_clock_alarm_t){.used = true, .on = true, .volume = (uint8_t)volume};
    if (!aka_clock_parse_time(time, &alarm->hour, &alarm->minute) ||
        !aka_clock_parse_days(days, &alarm->days)) {
        abort();
    }
    snprintf(alarm->source, sizeof(alarm->source), "%s", source);
    aka_clock_core_changed();
    aka_clock_core_tick();
}

void fake_key(aka_key_id_t key, aka_key_action_t action)
{
    const aka_event_key_t event = {.key = key, .action = action};
    aka_clock_core_key(&event);
    aka_clock_core_tick();
}
