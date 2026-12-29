// The sleep timer: the volume runs down over the last 30 s, then playback
// pauses, the volume goes back and, if the setting says so, the player switches
// off. Plain C, tested on the host.
#include <stdio.h>

#include "aka_clock_state.h"
#include "esp_log.h"

#define TAG AKA_CLOCK_TAG_SLEEP
#define FADE_MS 30000u
#define RESTORE_MS 1000u     // after the pause has faded out
#define POWER_OFF_MS 2000u   // after the volume is back and saved
#define TRACK_END_MS 3000u   // a change of track this near its end is the end
#define TOAST_FADE "Sleep: fading out"

static aka_clock_sleep_state_t *sleeper(void)
{
    return &aka_clock_state.sleep;
}

// Back to the volume of before, at once: playback goes on.
static void unfade(void)
{
    if (sleeper()->fading && aka_clock_port_volume() == sleeper()->level) {
        (void)aka_clock_port_set_volume(sleeper()->from);
    }
    sleeper()->fading = false;
}

void aka_clock_core_sleep_cancel(void)
{
    if (sleeper()->mode == AKA_CLOCK_SLEEP_OFF) {
        return;
    }
    unfade();
    sleeper()->mode = AKA_CLOCK_SLEEP_OFF;
    ESP_LOGI(TAG, "off");
}

// For an alarm: the timer ends, and the volume of before the fade is owed
// rather than set, so that nothing gets louder.
void aka_clock_sleep_give_way(void)
{
    if (sleeper()->fading && aka_clock_port_volume() == sleeper()->level) {
        aka_clock_restore_later(sleeper()->from, RESTORE_MS);
    }
    sleeper()->fading = false;
    aka_clock_core_sleep_cancel();
}

static void start(aka_clock_sleep_t mode)
{
    // A new choice starts over: the volume is the one of before the fade.
    unfade();
    (void)aka_clock_restore_now();
    aka_clock_state.power_off = false;
    *sleeper() = (aka_clock_sleep_state_t){.mode = mode};
}

esp_err_t aka_clock_core_sleep_minutes(uint32_t minutes)
{
    if (minutes < 1 || minutes > AKA_CLOCK_SLEEP_MAX_MIN) {
        return ESP_ERR_INVALID_ARG;
    }
    if (aka_clock_core_ringing()) {
        return ESP_ERR_INVALID_STATE;
    }
    start(AKA_CLOCK_SLEEP_TIMED);
    sleeper()->end_ms = aka_clock_port_now_ms() + (uint64_t)minutes * MS_PER_MIN;
    sleeper()->end_wall = aka_clock_port_time() + (time_t)minutes * 60;
    sleeper()->shown_min = minutes;
    return ESP_OK;
}

esp_err_t aka_clock_core_sleep_track(void)
{
    aka_clock_player_t player;
    aka_clock_port_player(&player);
    if (aka_clock_core_ringing() || player.state == AKA_CLOCK_STOPPED) {
        return ESP_ERR_INVALID_STATE;
    }
    if (player.duration_ms == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    start(AKA_CLOCK_SLEEP_TRACK);
    sleeper()->track_left_ms = UINT32_MAX; // not seen yet
    return ESP_OK;
}

void aka_clock_core_sleep_line(char *out, size_t size)
{
    if (sleeper()->mode == AKA_CLOCK_SLEEP_TRACK) {
        snprintf(out, size, "sleep: stops at end of track");
        return;
    }
    struct tm at;
    if (sleeper()->mode == AKA_CLOCK_SLEEP_OFF || localtime_r(&sleeper()->end_wall, &at) == NULL) {
        snprintf(out, size, "sleep: off");
        return;
    }
    snprintf(out, size, "sleep: stops at %02d:%02d:%02d%s", at.tm_hour, at.tm_min, at.tm_sec,
             aka_clock_time_set(sleeper()->end_wall) ? "" : " (clock not set)");
}

static void finish(uint64_t now)
{
    aka_clock_player_t player;
    aka_clock_port_player(&player);
    const bool paused = player.state != AKA_CLOCK_PLAYING || aka_clock_port_pause();
    if (sleeper()->fading && aka_clock_port_volume() == sleeper()->level) {
        aka_clock_restore_later(sleeper()->from, RESTORE_MS);
        // What cannot be paused (a computer's sound) stays silent until it ends.
        aka_clock_state.restore_when_quiet = !paused;
    }
    sleeper()->fading = false;
    sleeper()->mode = AKA_CLOCK_SLEEP_OFF;
    ESP_LOGI(TAG, "stopped");
    // A sound that goes on is a computer's: it is not switched off under it.
    if (!paused || !aka_clock_port_sleep_power_off()) {
        return;
    }
    // Switched off there is no clock: an alarm would be lost.
    if (aka_clock_state.any_on || aka_clock_state.ring.phase != AKA_CLOCK_RING_OFF) {
        ESP_LOGI(TAG, "an alarm is set, staying on");
        aka_clock_port_toast("Alarm set, staying on");
        return;
    }
    aka_clock_state.power_off = true;
    aka_clock_state.power_off_ms = now + POWER_OFF_MS;
}

// The volume for `left_ms` of the last 30 s. false: the user has taken over.
static bool fade(uint32_t left_ms)
{
    if (!sleeper()->fading) {
        sleeper()->fading = true;
        sleeper()->from = aka_clock_port_volume();
        sleeper()->level = sleeper()->from;
        ESP_LOGI(TAG, "fade");
        aka_clock_port_toast(TOAST_FADE);
    }
    if (aka_clock_port_volume() != sleeper()->level) {
        ESP_LOGI(TAG, "volume changed, off");
        sleeper()->fading = false;
        sleeper()->mode = AKA_CLOCK_SLEEP_OFF;
        aka_clock_port_toast("Sleep timer off");
        return false;
    }
    const int wanted = (int)(((uint64_t)sleeper()->from * left_ms + FADE_MS / 2) / FADE_MS);
    if (wanted != sleeper()->level && aka_clock_port_set_volume(wanted)) {
        sleeper()->level = aka_clock_port_volume();
    }
    return true;
}

static void tick_timed(uint64_t now)
{
    const uint64_t left = sleeper()->end_ms > now ? sleeper()->end_ms - now : 0;
    aka_clock_player_t player;
    aka_clock_port_player(&player);
    if (left <= FADE_MS && (sleeper()->fading || player.state == AKA_CLOCK_PLAYING)
        && !fade((uint32_t)left)) {
        return;
    }
    if (left == 0) {
        finish(now);
    }
}

// Seconds left of what plays; UINT32_MAX if unknown.
static uint32_t track_left(const aka_clock_player_t *player)
{
    if (player->duration_ms == 0) {
        return UINT32_MAX;
    }
    return player->duration_ms > player->position_ms ? player->duration_ms - player->position_ms
                                                     : 0;
}

static void tick_track(uint64_t now)
{
    aka_clock_player_t player;
    aka_clock_port_player(&player);
    if (player.state == AKA_CLOCK_STOPPED) {
        finish(now);
        return;
    }
    const uint32_t left = track_left(&player);
    if (player.state != AKA_CLOCK_PLAYING) {
        return;
    }
    // The next track may be seen here before its event arrives.
    if (sleeper()->track_left_ms <= TRACK_END_MS && left > sleeper()->track_left_ms) {
        finish(now);
        return;
    }
    sleeper()->track_left_ms = left;
    if (left <= FADE_MS) {
        (void)fade(left);
    } else {
        unfade(); // a seek back, or a skip
    }
}

void aka_clock_core_track_changed(void)
{
    if (sleeper()->mode != AKA_CLOCK_SLEEP_TRACK) {
        return;
    }
    if (sleeper()->track_left_ms <= TRACK_END_MS) {
        finish(aka_clock_port_now_ms());
    }
    // Else it was skipped: the end of the new one counts.
}

void aka_clock_sleep_tick(uint64_t now)
{
    if (sleeper()->mode == AKA_CLOCK_SLEEP_TIMED) {
        tick_timed(now);
    } else if (sleeper()->mode == AKA_CLOCK_SLEEP_TRACK) {
        tick_track(now);
    }
}
