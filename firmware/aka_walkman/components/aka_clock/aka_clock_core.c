// The engine: which alarm is due, when the clock is fetched, and the status.
// Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_clock_state.h"
#include "esp_log.h"

#define TAG AKA_CLOCK_TAG_ALARM
#define LATE_S 90           // an alarm that is found this late still rings
#define JUMP_S 60           // the clock was set: the alarms are computed again
#define BOOT_SYNC_MS 15000u // lets the boot settle
#define SYNC_TIMEOUT_MS 60000u
#define SYNC_EVERY_MS (24u * 60 * MS_PER_MIN)
#define SYNC_RETRY_MS (30u * MS_PER_MIN) // while there is no time at all

AKA_CLOCK_PSRAM aka_clock_state_t aka_clock_state;

void aka_clock_core_reset(void)
{
    memset(&aka_clock_state, 0, sizeof(aka_clock_state));
    aka_clock_state.reload = true;
    aka_clock_state.next_sync_ms = aka_clock_port_now_ms() + BOOT_SYNC_MS;
}

// ---------------- the volume after a fade ----------------

void aka_clock_restore_later(int volume, uint32_t after_ms)
{
    aka_clock_state.restore = true;
    aka_clock_state.restore_when_quiet = false;
    aka_clock_state.restore_to = volume;
    aka_clock_state.restore_expect = aka_clock_port_volume();
    aka_clock_state.restore_ms = aka_clock_port_now_ms() + after_ms;
}

// The volume that is owed, else the one there is; nothing is set.
int aka_clock_restore_take(void)
{
    const int volume = aka_clock_port_volume();
    const bool owed = aka_clock_state.restore && volume == aka_clock_state.restore_expect;
    aka_clock_state.restore = false;
    return owed ? aka_clock_state.restore_to : volume;
}

int aka_clock_restore_now(void)
{
    if (aka_clock_state.restore) {
        aka_clock_state.restore = false;
        if (aka_clock_port_volume() == aka_clock_state.restore_expect) {
            (void)aka_clock_port_set_volume(aka_clock_state.restore_to);
        }
    }
    return aka_clock_port_volume();
}

// ---------------- the alarms ----------------

static void reload(time_t now)
{
    aka_clock_state_t *state = &aka_clock_state;
    const bool had_any = state->any_on;
    state->any_on = false;
    for (size_t i = 0; i < AKA_CLOCK_ALARMS; i++) {
        if (!aka_clock_port_alarm(i, &state->alarms[i])) {
            state->alarms[i] = (aka_clock_alarm_t){0};
        }
        const bool armed = state->alarms[i].used && state->alarms[i].on;
        state->any_on = state->any_on || armed;
        state->next_at[i] = armed && aka_clock_time_set(now)
                                ? aka_clock_next_after(&state->alarms[i], now)
                                : 0;
    }
    // The first alarm: the clock is checked before it is relied on.
    if (state->any_on && !had_any && !state->synced) {
        state->next_sync_ms = state->next_sync_ms > aka_clock_port_now_ms() + BOOT_SYNC_MS
                                  ? aka_clock_port_now_ms()
                                  : state->next_sync_ms;
    }
    state->reload = false;
}

// Whether the clock moved in another way than by time passing.
static bool jumped(time_t now, uint64_t now_ms)
{
    const aka_clock_state_t *state = &aka_clock_state;
    if (state->wall_ms == 0) {
        return false;
    }
    const time_t expected = state->wall + (time_t)((now_ms - state->wall_ms) / MS_PER_S);
    return llabs((long long)(now - expected)) > JUMP_S;
}

// Of the alarms that are due, the first rings; the others count as done.
static void check_alarms(time_t now, uint64_t now_ms)
{
    aka_clock_state_t *state = &aka_clock_state;
    const aka_clock_alarm_t *due = NULL;
    for (size_t i = 0; i < AKA_CLOCK_ALARMS; i++) {
        const time_t at = state->next_at[i];
        if (at == 0 || now < at) {
            continue;
        }
        state->next_at[i] = aka_clock_next_after(&state->alarms[i], now);
        if (now - at >= LATE_S) {
            ESP_LOGW(TAG, "missed n=%u", (unsigned)i + 1);
        } else if (due != NULL) {
            ESP_LOGI(TAG, "same minute, n=%u skipped", (unsigned)i + 1);
        } else {
            due = &state->alarms[i];
            ESP_LOGI(TAG, "fire n=%u time=%02u:%02u source=%s", (unsigned)i + 1,
                     (unsigned)due->hour, (unsigned)due->minute, due->source);
        }
    }
    if (due == NULL) {
        return;
    }
    if (aka_clock_core_ringing()) {
        ESP_LOGI(TAG, "one is ringing already");
        return;
    }
    aka_clock_ring_fire(due, now_ms);
}

// ---------------- the clock ----------------

static void end_sync(uint64_t now_ms)
{
    aka_clock_state_t *state = &aka_clock_state;
    state->syncing = false;
    state->sync_asked = false;
    aka_clock_port_wifi(false);
    state->next_sync_ms =
        now_ms + (aka_clock_time_set(aka_clock_port_time()) ? SYNC_EVERY_MS : SYNC_RETRY_MS);
}

// Once a day while an alarm is on, and whenever it was asked for.
static void check_sync(time_t now, uint64_t now_ms)
{
    aka_clock_state_t *state = &aka_clock_state;
    if (state->syncing) {
        if (now_ms >= state->sync_deadline_ms) {
            ESP_LOGW(TAG, "time not fetched");
            end_sync(now_ms);
        }
        return;
    }
    if (!state->sync_asked) {
        if (!state->any_on || now_ms < state->next_sync_ms) {
            return;
        }
        const bool old = !state->synced || now_ms - state->synced_ms >= SYNC_EVERY_MS;
        if (aka_clock_time_set(now) && !old) {
            state->next_sync_ms = state->synced_ms + SYNC_EVERY_MS;
            return;
        }
    }
    state->syncing = true;
    state->sync_deadline_ms = now_ms + SYNC_TIMEOUT_MS;
    ESP_LOGI(TAG, "fetching the time");
    aka_clock_port_wifi(true);
}

void aka_clock_core_synced(void)
{
    aka_clock_state.synced = true;
    aka_clock_state.synced_ms = aka_clock_port_now_ms();
    if (aka_clock_state.syncing) {
        end_sync(aka_clock_state.synced_ms);
    }
}

void aka_clock_core_request_sync(void)
{
    aka_clock_state.sync_asked = true;
}

void aka_clock_core_changed(void)
{
    aka_clock_state.reload = true;
}

// ---------------- the tick ----------------

// Light sleep is held off while there is sound to start or keep up, and while
// the clock is fetched.
static void hold_awake(void)
{
    const bool wanted = aka_clock_core_ringing() || aka_clock_state.syncing;
    if (wanted != aka_clock_state.awake) {
        aka_clock_state.awake = wanted;
        aka_clock_port_hold_awake(wanted);
    }
}

void aka_clock_core_tick(void)
{
    aka_clock_state_t *state = &aka_clock_state;
    const uint64_t now_ms = aka_clock_port_now_ms();
    const time_t now = aka_clock_port_time();
    if (state->reload || jumped(now, now_ms) ||
        (aka_clock_time_set(now) && !aka_clock_time_set(state->wall))) {
        reload(now);
    }
    state->wall = now;
    state->wall_ms = now_ms;
    check_alarms(now, now_ms);
    hold_awake(); // before a source is started
    aka_clock_ring_tick(now_ms);
    aka_clock_sleep_tick(now_ms);
    aka_clock_player_t player = {0};
    if (state->restore && state->restore_when_quiet) {
        aka_clock_port_player(&player);
    }
    if (state->restore && now_ms >= state->restore_ms && player.state != AKA_CLOCK_PLAYING) {
        (void)aka_clock_restore_now();
    }
    check_sync(now, now_ms);
    hold_awake();
    if (state->power_off && now_ms >= state->power_off_ms) {
        state->power_off = false;
        aka_clock_port_power_off();
    }
}

bool aka_clock_core_ringing(void)
{
    const aka_clock_ring_t phase = aka_clock_state.ring.phase;
    return phase == AKA_CLOCK_RING_STARTING || phase == AKA_CLOCK_RING_ON;
}

void aka_clock_core_key(const aka_event_key_t *key)
{
    aka_clock_ring_key(key);
}

aka_clock_status_t aka_clock_core_status(void)
{
    const aka_clock_state_t *state = &aka_clock_state;
    const uint64_t now_ms = aka_clock_port_now_ms();
    aka_clock_status_t status = {
        .ring = state->ring.phase,
        .ring_hour = state->ring.alarm.hour,
        .ring_minute = state->ring.alarm.minute,
        .sleep = state->sleep.mode,
        .time_set = aka_clock_time_set(aka_clock_port_time()),
        .syncing = state->syncing,
    };
    if (status.ring == AKA_CLOCK_RING_SNOOZED && state->ring.snooze_until_ms > now_ms) {
        status.snooze_left_s =
            (uint32_t)((state->ring.snooze_until_ms - now_ms + MS_PER_S - 1) / MS_PER_S);
    }
    if (status.sleep == AKA_CLOCK_SLEEP_TIMED && state->sleep.end_ms > now_ms) {
        status.sleep_left_s =
            (uint32_t)((state->sleep.end_ms - now_ms + MS_PER_S - 1) / MS_PER_S);
    }
    for (size_t i = 0; i < AKA_CLOCK_ALARMS; i++) {
        const time_t at = state->next_at[i];
        if (at != 0 && (status.next_alarm == 0 || at < status.next_alarm)) {
            status.next_alarm = at;
        }
    }
    return status;
}
