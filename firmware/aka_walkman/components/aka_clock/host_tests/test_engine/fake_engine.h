// A fake board and a fake clock under the engine of aka_clock.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "aka_clock_priv.h"

#define FAKE_STARTS_MAX 32

typedef struct {
    uint64_t now_ms;
    uint32_t reads; // of the clock since the last step
    time_t boot_wall; // the wall clock at now_ms == 0
    aka_clock_alarm_t alarms[AKA_CLOCK_ALARMS];
    bool power_off_setting;
    int volume;
    int loudest; // the highest volume while something sounded
    int start_volume;
    int plug;
    aka_clock_player_t player;
    uint64_t frames;
    bool ready;
    // Which sources make a sound: by their start of the name; NULL: all.
    const char *silent;  // starts, but nothing is heard
    const char *failing; // does not start
    int starts;
    char started[FAKE_STARTS_MAX][64];
    int volume_at_start[FAKE_STARTS_MAX];
    int pauses;
    int silences;
    int leaves; // silences after which nothing else follows
    bool unpausable;
    bool held; // playing, but nothing is put out
    int dac_ups;
    bool awake;
    bool wifi;
    int wifi_ups;
    int power_offs;
    int ring_shows;
    char toast[64];
} fake_t;

extern fake_t fake;

// A fresh board at the local time `wall` ("2026-11-03 06:59:00"), in `zone`.
void fake_start(const char *zone, const char *wall);
// The epoch of a local time.
time_t fake_at(const char *wall);
// Lets time pass in steps of 500 ms, with a tick after each.
void fake_run_ms(uint64_t ms);
// Puts an alarm into a slot and tells the engine.
void fake_alarm(int slot, const char *time, const char *days, const char *source, int volume);
void fake_key(aka_key_id_t key, aka_key_action_t action);
