// A ringing alarm: its source and the two it falls back to, the fade-in,
// snooze and stop. The volume starts at 0 before any source is started and only
// this file raises it, one step at a time; whoever else changes it ends the
// fade. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_clock_state.h"
#include "esp_log.h"

#define TAG AKA_CLOCK_TAG_ALARM
#define FADE_MS 60000u
#define FADE_STEPS 60
#define SNOOZE_MS (AKA_CLOCK_SNOOZE_MIN * MS_PER_MIN)
#define RING_MAX_MS (AKA_CLOCK_RING_MAX_MIN * MS_PER_MIN)
#define READY_MS 8000u    // for the mode to switch
#define SOUND_MS 10000u   // for a local source to be heard
#define RADIO_MS 30000u   // for Wi-Fi and the station
#define STALLED_MS 30000u // playing without sound
#define ENDED_MS 1500u    // stopped: the source is over
#define HELD_MS 8000u     // longer than the headphone rules take to measure
#define SHORT_MS 3000u    // a source that ends this fast is broken
#define UNPLUGGED_MS 2000u // shorter is the DAC finding its bearings
#define RESTORE_MS 1000u

static aka_clock_ring_state_t *ring(void)
{
    return &aka_clock_state.ring;
}

static const char *source_of(aka_clock_attempt_t attempt)
{
    switch (attempt) {
    case AKA_CLOCK_ATTEMPT_CHOSEN: return ring()->alarm.source;
    case AKA_CLOCK_ATTEMPT_LAST: return AKA_CLOCK_SOURCE_LAST;
    case AKA_CLOCK_ATTEMPT_TONE: break;
    }
    return AKA_CLOCK_SOURCE_TONE;
}

static bool is_radio(const char *source)
{
    return strncmp(source, AKA_CLOCK_RADIO_PREFIX, strlen(AKA_CLOCK_RADIO_PREFIX)) == 0;
}

static void begin_attempt(aka_clock_attempt_t attempt, uint64_t now)
{
    ring()->attempt = attempt;
    ring()->phase = AKA_CLOCK_RING_STARTING;
    ring()->started = false;
    ring()->heard = false;
    ring()->pulled = false;
    ring()->stage_ms = now;
    aka_clock_port_silence(false);
}

// The next source down; the tone is tried again and again.
static void fall_back(const char *why, uint64_t now)
{
    aka_clock_attempt_t next = AKA_CLOCK_ATTEMPT_TONE;
    if (ring()->attempt == AKA_CLOCK_ATTEMPT_CHOSEN &&
        strcmp(ring()->alarm.source, AKA_CLOCK_SOURCE_LAST) != 0) {
        next = AKA_CLOCK_ATTEMPT_LAST;
    }
    ESP_LOGW(TAG, "%s: %s, now %s", source_of(ring()->attempt), why, source_of(next));
    begin_attempt(next, now);
}

// The start of an alarm and of a snooze's end.
static bool set_level(int level);

static void ring_again(uint64_t now)
{
    // Quiet first: what still plays must not get any louder before it stops.
    ring()->before = aka_clock_restore_take();
    ring()->level = 0;
    ring()->owned = false;
    (void)set_level(0);
    ring()->target = ring()->alarm.volume;
    if (ring()->new_plug) { // still the safe level after a snooze
        const int safe = aka_clock_port_start_volume();
        ring()->target = ring()->target < safe ? ring()->target : safe;
    }
    ring()->fading = false;
    ring()->fade_step = 0;
    ring()->absent = false;
    begin_attempt(AKA_CLOCK_ATTEMPT_CHOSEN, now);
    aka_clock_port_show_ring(true);
}

void aka_clock_ring_fire(const aka_clock_alarm_t *alarm)
{
    aka_clock_sleep_give_way();
    // A snoozed alarm gives way to this one.
    const uint64_t now = aka_clock_port_now_ms();
    *ring() = (aka_clock_ring_state_t){.alarm = *alarm, .fired_ms = now};
    ring()->plug = AKA_CLOCK_PLUG_UNKNOWN;
    ring()->phase = AKA_CLOCK_RING_STARTING;
    aka_clock_state.awake = true;
    aka_clock_port_hold_awake(true);
    ring_again(now);
}

// ---------------- starting ----------------

// The volume of this alarm on the DAC, before sound can come.
static bool set_level(int level)
{
    if (!aka_clock_port_set_volume(level) || aka_clock_port_volume() != level) {
        return false;
    }
    ring()->level = level;
    ring()->owned = true;
    return true;
}

// Somebody else changed the volume (the console, the headphone rules, the
// battery limit): theirs stands, and the fade ends.
static void follow_volume(void)
{
    if (ring()->owned && aka_clock_port_volume() != ring()->level) {
        ring()->level = aka_clock_port_volume();
        ring()->fading = false;
        ring()->fade_step = FADE_STEPS;
        ESP_LOGI(TAG, "fade ends, volume changed to %d", ring()->level);
    }
}

static void start_source(uint64_t now)
{
    const char *source = source_of(ring()->attempt);
    if (!aka_clock_port_ready(source) && now - ring()->stage_ms < READY_MS) {
        return;
    }
    if (!set_level(ring()->level)) {
        return; // never a source at a volume that is not ours: tried again
    }
    aka_clock_port_dac_up();
    ring()->started = true;
    ring()->start_ms = aka_clock_port_now_ms();
    ring()->frames = aka_clock_port_frames();
    const esp_err_t err = aka_clock_port_start(source);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "start source=%s vol=%d", source, ring()->level);
    } else if (ring()->attempt != AKA_CLOCK_ATTEMPT_TONE) {
        fall_back(esp_err_to_name(err), now);
    } else {
        ESP_LOGE(TAG, "tone rc=%s", esp_err_to_name(err));
    }
}

static void wait_for_sound(uint64_t now)
{
    aka_clock_player_t player;
    aka_clock_port_player(&player);
    const uint64_t frames = aka_clock_port_frames();
    if (frames > ring()->frames && player.state == AKA_CLOCK_PLAYING) {
        ring()->frames = frames;
        ring()->phase = AKA_CLOCK_RING_ON;
        ring()->heard = true;
        ring()->sound_ms = now;
        ESP_LOGI(TAG, "sound source=%s", source_of(ring()->attempt));
        if (!ring()->fading && ring()->fade_step == 0) {
            ring()->fading = true;
            ring()->fade_ms = now;
        }
        return;
    }
    const uint32_t limit = is_radio(source_of(ring()->attempt)) ? RADIO_MS : SOUND_MS;
    if (now - ring()->start_ms >= limit) {
        fall_back("no sound", now);
    }
}

// ---------------- while it sounds ----------------

static void fade(uint64_t now)
{
    if (!ring()->fading) {
        return;
    }
    const uint64_t passed = now - ring()->fade_ms;
    const int step = passed >= FADE_MS ? FADE_STEPS : (int)(passed * FADE_STEPS / FADE_MS);
    if (step == ring()->fade_step) {
        return;
    }
    const int wanted = ring()->target * step / FADE_STEPS;
    if (wanted > ring()->level && !set_level(wanted)) {
        return;
    }
    ring()->fade_step = step;
    ring()->fading = step < FADE_STEPS;
    ESP_LOGI(TAG, "fade step=%d vol=%d", step, ring()->level);
}

// From now on no more than the safe level: headphones may be new in the ears.
static void cap_at_safe_level(void)
{
    const int safe = aka_clock_port_start_volume();
    ring()->new_plug = true;
    ring()->target = ring()->target < safe ? ring()->target : safe;
    if (aka_clock_port_volume() > ring()->target) {
        (void)aka_clock_port_set_volume(ring()->target);
        ring()->level = aka_clock_port_volume();
    }
}

// Headphones that go in while it rings get no more than the safe level.
static void watch_plug(uint64_t now)
{
    const int plug = aka_clock_port_headphones();
    if (plug == AKA_CLOCK_PLUG_UNKNOWN) {
        ring()->absent = false;
        return;
    }
    if (plug == 0) {
        ring()->pulled = ring()->phase == AKA_CLOCK_RING_ON;
        if (!ring()->absent) {
            ring()->absent = true;
            ring()->absent_ms = now;
        } else if (now - ring()->absent_ms >= UNPLUGGED_MS && ring()->plug != 0) {
            ring()->plug = 0;
            ESP_LOGW(TAG, "no headphones, it cannot be heard");
        }
        return;
    }
    ring()->absent = false;
    if (ring()->plug == 0) {
        // During a snooze the volume is the user's: the cap is for later.
        if (ring()->phase == AKA_CLOCK_RING_SNOOZED) {
            const int safe = aka_clock_port_start_volume();
            ring()->new_plug = true;
            ring()->target = ring()->target < safe ? ring()->target : safe;
        } else {
            cap_at_safe_level();
        }
        ESP_LOGI(TAG, "headphones in, not above vol=%d", ring()->target);
    }
    ring()->plug = plug;
}

// A source that ends is started again; one that gives nothing is given up.
static void watch_sound(uint64_t now)
{
    aka_clock_player_t player;
    aka_clock_port_player(&player);
    const uint64_t frames = aka_clock_port_frames();
    if (frames > ring()->frames) {
        ring()->frames = frames;
        ring()->sound_ms = now;
        return;
    }
    // Held by the headphone rules after a pulled plug, which they leave so. Any
    // key snoozes, so nobody chose it: the source starts over, at the safe level.
    // A station is held where only the silence shows it.
    const bool paused = player.state == AKA_CLOCK_PAUSED;
    if (paused || (ring()->pulled && player.state == AKA_CLOCK_PLAYING)) {
        if (now - ring()->sound_ms >= HELD_MS) {
            ring()->pulled = false;
            cap_at_safe_level();
            begin_attempt(ring()->attempt, now);
        }
        return;
    }
    const uint32_t limit = player.state == AKA_CLOCK_STOPPED ? ENDED_MS : STALLED_MS;
    if (now - ring()->sound_ms < limit) {
        return;
    }
    if (ring()->attempt != AKA_CLOCK_ATTEMPT_TONE &&
        (player.state != AKA_CLOCK_STOPPED || ring()->sound_ms - ring()->start_ms < SHORT_MS)) {
        fall_back("the sound stopped", now);
        return;
    }
    begin_attempt(ring()->attempt, now); // once more
}

// ---------------- the tick, the keys and the end ----------------

void aka_clock_ring_tick(uint64_t now)
{
    if (ring()->phase == AKA_CLOCK_RING_OFF) {
        return;
    }
    if (now - ring()->fired_ms >= RING_MAX_MS) {
        aka_clock_ring_end("time is up");
        return;
    }
    if (ring()->phase == AKA_CLOCK_RING_SNOOZED) {
        watch_plug(now);
        if (now >= ring()->snooze_until_ms) {
            ESP_LOGI(TAG, "snooze over");
            aka_clock_state.awake = true;
            aka_clock_port_hold_awake(true);
            ring_again(now);
        }
        return;
    }
    follow_volume();
    watch_plug(now);
    fade(now);
    if (ring()->phase == AKA_CLOCK_RING_ON) {
        watch_sound(now);
    } else if (!ring()->started) {
        start_source(now);
    } else {
        wait_for_sound(now);
    }
}

// The sound stops, and the volume goes back: never above what was just heard.
static void quiet(void)
{
    const bool local = ring()->attempt != AKA_CLOCK_ATTEMPT_TONE &&
                       !is_radio(source_of(ring()->attempt));
    if (local && ring()->phase == AKA_CLOCK_RING_ON) {
        aka_clock_port_pause(); // the track stays, for a press of play
    } else {
        aka_clock_port_silence(true); // also what was asked for and not yet heard
    }
    int cap = ring()->alarm.volume;
    if (ring()->new_plug && ring()->target < cap) {
        cap = ring()->target;
    }
    aka_clock_restore_later(ring()->before < cap ? ring()->before : cap, RESTORE_MS);
}

void aka_clock_ring_end(const char *why)
{
    if (ring()->phase == AKA_CLOCK_RING_OFF) {
        return;
    }
    if (ring()->phase != AKA_CLOCK_RING_SNOOZED) {
        quiet();
    }
    ring()->phase = AKA_CLOCK_RING_OFF;
    aka_clock_port_show_ring(false);
    ESP_LOGI(TAG, "stop: %s", why);
}

void aka_clock_core_stop(void)
{
    aka_clock_ring_end("asked");
}

void aka_clock_core_snooze(void)
{
    if (!aka_clock_core_ringing()) {
        return;
    }
    quiet();
    ring()->phase = AKA_CLOCK_RING_SNOOZED;
    ring()->snooze_until_ms = aka_clock_port_now_ms() + SNOOZE_MS;
    ESP_LOGI(TAG, "snooze %d min", AKA_CLOCK_SNOOZE_MIN);
    char text[32];
    snprintf(text, sizeof(text), "Snooze %d min", AKA_CLOCK_SNOOZE_MIN);
    aka_clock_port_toast(text);
}

// A long push of the knob stops; any other key snoozes, at its release so that
// nothing of the press is left over for the screen below.
void aka_clock_ring_key(const aka_event_key_t *key)
{
    if (!aka_clock_core_ringing()) {
        return;
    }
    if (key->key == AKA_KEY_ENC) {
        if (key->action == AKA_KEY_LONG) {
            aka_clock_ring_end("long push");
        } else if (key->action == AKA_KEY_PUSH || key->action == AKA_KEY_ROTATE) {
            aka_clock_core_snooze();
        }
    } else if (key->action == AKA_KEY_RELEASE) {
        aka_clock_core_snooze();
    }
}
