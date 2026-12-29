// What the events of the firmware, `ui event` and the API do to the screens.
// Plain C, tested on the host. The port lock guards `state`; it is never held
// while calling into the UI.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_extra_priv.h"
#include "esp_log.h"

#define ERROR_NO_SD "E01"
#define ERROR_DAC "E02"
#define TOAST_BATTERY_LOW "LOW BATTERY"

static const char *TAG = "ui";

static struct {
    bool charging;
    bool charge_wanted; // charging and idle, as last seen
    bool warning_over;  // charging started after the critical warning
    int percent;
    char progress_text[AKA_EXTRA_PROGRESS_BYTES];
    char error[AKA_EXTRA_CODE_BYTES];
    bool error_cleared;
    uint32_t reports;      // progress reports so far
    uint32_t error_after;  // reports made before the latest error
    uint32_t stale_up_to;  // reports that an error on screen has replaced
    uint32_t error_ms;     // when the latest error was reported
    bool covered;          // the warning or lock notice hides an update or error
    bool opening;          // a progress screen is on its way
    uint32_t opening_ms;
    bool warned;           // the critical battery warning has come up
    bool closing[AKA_EXTRA_SCREEN_COUNT];
    uint32_t closing_ms[AKA_EXTRA_SCREEN_COUNT];
    bool locked;
    uint32_t lock_until_ms;
} state;

static atomic_uint visible; // bit n: screen n

void aka_extra_state_reset(void)
{
    aka_extra_port_lock();
    memset(&state, 0, sizeof(state));
    aka_extra_port_unlock();
    atomic_store(&visible, 0);
    aka_extra_bands_reset();
}

void aka_extra_shown(aka_extra_screen_t screen, bool shown)
{
    const unsigned bit = 1u << screen;
    if (shown) {
        aka_extra_port_lock();
        state.closing[screen] = false;
        state.opening = state.opening && screen != AKA_EXTRA_PROGRESS;
        aka_extra_port_unlock();
        atomic_fetch_or(&visible, bit);
    } else {
        atomic_fetch_and(&visible, ~bit);
    }
    aka_extra_port_wake();
}

bool aka_extra_visible(aka_extra_screen_t screen)
{
    return (atomic_load(&visible) & (1u << screen)) != 0;
}

void aka_extra_close(aka_extra_screen_t screen)
{
    const uint32_t now = aka_extra_port_now_ms();
    aka_extra_port_lock();
    const bool asked = state.closing[screen]
                       && now - state.closing_ms[screen] < AKA_EXTRA_CLOSE_RETRY_MS;
    if (!asked) {
        state.closing[screen] = true;
        state.closing_ms[screen] = now;
    }
    aka_extra_port_unlock();
    if (!asked) {
        (void)aka_ui_pop(); // a lost message is logged by the UI
    }
}

static void close_if_visible(aka_extra_screen_t screen)
{
    if (aka_extra_visible(screen)) {
        aka_extra_close(screen);
    }
}

static unsigned meters_visible(void)
{
    return atomic_load(&visible) & (1u << AKA_EXTRA_SPECTRUM | 1u << AKA_EXTRA_VU);
}

static unsigned animated_visible(void)
{
    return atomic_load(&visible)
           & (1u << AKA_EXTRA_SPLASH | 1u << AKA_EXTRA_CHARGING | 1u << AKA_EXTRA_LOCKED
              | 1u << AKA_EXTRA_PROGRESS);
}

uint32_t aka_extra_tick_period_ms(void)
{
    if (meters_visible() != 0 || aka_extra_listening()) {
        return AKA_EXTRA_METER_PERIOD_MS;
    }
    return animated_visible() != 0 ? AKA_EXTRA_ANIMATION_MS : 0;
}

bool aka_extra_tick_draws(void)
{
    return meters_visible() != 0 || animated_visible() != 0;
}

// A lost message is logged by the UI.
static void show(const char *screen)
{
    (void)aka_ui_show(screen);
    aka_ui_redraw();
}

// On top of whatever is there, without closing anything above an older copy.
static void cover(aka_extra_screen_t which, const char *screen)
{
    if (!aka_extra_visible(which)) {
        (void)aka_ui_push(screen);
    }
    aka_ui_redraw();
}

bool aka_extra_charging_idle(void)
{
    aka_extra_port_lock();
    const bool charging = state.charging;
    aka_extra_port_unlock();
    return charging && aka_extra_port_idle();
}

static bool update_or_error_seen(void)
{
    return aka_extra_visible(AKA_EXTRA_PROGRESS) || aka_extra_visible(AKA_EXTRA_ERROR);
}

static bool warning_or_notice_seen(void)
{
    return aka_extra_visible(AKA_EXTRA_WARNING) || aka_extra_visible(AKA_EXTRA_LOCKED);
}

// Before the warning or the lock notice goes up: notes what it will hide. This
// only counts while one of the two is up, so it cannot outlive what it notes.
static void note_covered(void)
{
    const bool seen = update_or_error_seen();
    const bool again = warning_or_notice_seen();
    aka_extra_port_lock();
    state.covered = seen || (again && state.covered);
    aka_extra_port_unlock();
}

// The charging screen opens when "charging and idle" starts to hold. A key
// closes it, and it stays closed until that stops and starts again. It does not
// open over an update or an error, also not one that the warning or the lock
// notice hides; the next change asks again.
static void charging_changed(void)
{
    const bool wanted = aka_extra_charging_idle();
    const bool seen = update_or_error_seen();
    const bool hiding = warning_or_notice_seen();
    aka_extra_port_lock();
    const bool blocked = seen || (hiding && state.covered);
    const bool starts = wanted && !blocked && !state.charge_wanted;
    state.charge_wanted = wanted && (state.charge_wanted || !blocked);
    aka_extra_port_unlock();
    if (!wanted) {
        close_if_visible(AKA_EXTRA_CHARGING);
    }
    if (starts) {
        cover(AKA_EXTRA_CHARGING, "charging");
    } else {
        aka_ui_redraw();
    }
}

static void set_charging(const aka_event_charge_t *charge)
{
    aka_extra_port_lock();
    state.charging = charge->state == AKA_CHARGE_CHARGING;
    state.warning_over = state.warning_over || state.charging;
    aka_extra_port_unlock();
    // Before the charging screen opens: this pop must not take that one.
    if (charge->state == AKA_CHARGE_CHARGING) {
        close_if_visible(AKA_EXTRA_WARNING);
    }
    charging_changed();
}

static void critical_battery(void)
{
    note_covered();
    aka_extra_port_lock();
    state.warning_over = false;
    state.warned = true;
    aka_extra_port_unlock();
    show("battery");
}

bool aka_extra_warning_over(void)
{
    aka_extra_port_lock();
    const bool over = state.warning_over;
    aka_extra_port_unlock();
    return over;
}

static void set_locked(bool locked)
{
    aka_extra_port_lock();
    state.locked = locked;
    state.lock_until_ms = aka_extra_port_now_ms(); // the notice is over
    aka_extra_port_unlock();
    aka_ui_status_set(AKA_ICON_LOCK, locked);
    if (!locked) {
        close_if_visible(AKA_EXTRA_LOCKED);
    }
    aka_ui_redraw();
}

// A press that the lock refused. Releases and repeats add nothing.
static void refused_key(const aka_event_key_t *key)
{
    if (key->action != AKA_KEY_PRESS && key->action != AKA_KEY_PUSH
        && key->action != AKA_KEY_ROTATE) {
        return;
    }
    aka_extra_port_lock();
    state.locked = true;
    state.lock_until_ms = aka_extra_port_now_ms() + AKA_EXTRA_LOCK_MS;
    aka_extra_port_unlock();
    note_covered();
    cover(AKA_EXTRA_LOCKED, "locked");
}

bool aka_extra_lock_notice_due(void)
{
    aka_extra_port_lock();
    const bool due = state.locked && (int32_t)(state.lock_until_ms - aka_extra_port_now_ms()) > 0;
    aka_extra_port_unlock();
    return due;
}

static void card_is_back(void)
{
    aka_extra_port_lock();
    state.error_cleared = strcmp(state.error, ERROR_NO_SD) == 0;
    const bool cleared = state.error_cleared;
    aka_extra_port_unlock();
    if (cleared) {
        close_if_visible(AKA_EXTRA_ERROR);
    }
}

bool aka_extra_error_cleared(void)
{
    aka_extra_port_lock();
    const bool cleared = state.error_cleared;
    aka_extra_port_unlock();
    return cleared;
}

void aka_extra_error_now(char code[AKA_EXTRA_CODE_BYTES])
{
    aka_extra_port_lock();
    memcpy(code, state.error, sizeof(state.error));
    aka_extra_port_unlock();
}

esp_err_t aka_ui_error(const char *code)
{
    if (code == NULL || code[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    // Formatted outside the lock, which only covers copies.
    char kept[AKA_EXTRA_CODE_BYTES];
    memset(kept, 0, sizeof(kept));
    snprintf(kept, sizeof(kept), "%s", code);
    const uint32_t now = aka_extra_port_now_ms();
    aka_extra_port_lock();
    memcpy(state.error, kept, sizeof(state.error));
    state.error_ms = now;
    state.error_cleared = false;
    state.error_after = state.reports;
    aka_extra_port_unlock();
    if (aka_extra_visible(AKA_EXTRA_ERROR)) {
        aka_extra_error_on_screen(); // it will not be entered again
    }
    ESP_LOGW(TAG, "error %s", code);
    const esp_err_t err = aka_ui_show("error");
    aka_ui_redraw();
    return err;
}

// A second push before the first progress screen is up would stack two.
static bool push_due(void)
{
    const uint32_t now = aka_extra_port_now_ms();
    aka_extra_port_lock();
    const bool due = !state.opening || now - state.opening_ms >= AKA_EXTRA_CLOSE_RETRY_MS;
    if (due) {
        state.opening = true;
        state.opening_ms = now;
    }
    aka_extra_port_unlock();
    return due;
}

esp_err_t aka_ui_progress(int percent, const char *text)
{
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    char kept[AKA_EXTRA_PROGRESS_BYTES];
    memset(kept, 0, sizeof(kept));
    snprintf(kept, sizeof(kept), "%s", text);
    aka_extra_port_lock();
    state.percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    memcpy(state.progress_text, kept, sizeof(state.progress_text));
    state.reports++;
    const bool warning_may_be_open = state.warned && !state.warning_over;
    aka_extra_port_unlock();
    // The critical battery warning and the lock notice stay up. A progress
    // screen underneath shows the newest report once they are gone; without
    // one, the next report opens it.
    esp_err_t err = ESP_OK;
    if (!aka_extra_visible(AKA_EXTRA_WARNING) && !aka_extra_visible(AKA_EXTRA_LOCKED)) {
        // aka_ui_show() would close what lies over an older progress screen,
        // the warning included.
        if (!warning_may_be_open) {
            err = aka_ui_show("progress");
        } else if (!aka_extra_visible(AKA_EXTRA_PROGRESS) && push_due()) {
            err = aka_ui_push("progress");
        }
    }
    aka_ui_redraw();
    return err;
}

// Not in aka_ui_error(): redraws queued before the error screen opens would
// close the progress screen first, and their pop would take the error.
void aka_extra_error_on_screen(void)
{
    aka_extra_port_lock();
    state.stale_up_to = state.error_after;
    aka_extra_port_unlock();
}

bool aka_extra_progress_over(void)
{
    aka_extra_port_lock();
    const bool over = state.reports != 0 && state.reports <= state.stale_up_to;
    aka_extra_port_unlock();
    return over;
}

bool aka_extra_error_settled(void)
{
    const uint32_t now = aka_extra_port_now_ms();
    aka_extra_port_lock();
    const bool settled = now - state.error_ms >= AKA_EXTRA_ERROR_SETTLE_MS;
    aka_extra_port_unlock();
    return settled;
}

int aka_extra_progress_now(char text[AKA_EXTRA_PROGRESS_BYTES])
{
    aka_extra_port_lock();
    const int percent = state.percent;
    memcpy(text, state.progress_text, sizeof(state.progress_text));
    aka_extra_port_unlock();
    return percent;
}

static void key_event(const aka_event_key_t *key)
{
    // Play/pause held: from every screen. A short press is the screen's.
    if (key->key == AKA_KEY_MX1 && key->action == AKA_KEY_LONG) {
        show("sources");
    }
}

void aka_extra_event(aka_event_id_t id, const void *data)
{
    switch (id) {
    case AKA_EVENT_BATT_LOW: (void)aka_ui_toast(TOAST_BATTERY_LOW); break;
    case AKA_EVENT_BATT_CRITICAL: critical_battery(); break;
    case AKA_EVENT_CHARGE_CHANGED: set_charging(data); break;
    case AKA_EVENT_PLAY_STARTED:
    case AKA_EVENT_PLAY_PAUSED:
    case AKA_EVENT_PLAY_STOPPED:
    case AKA_EVENT_SESSION_CHANGED: charging_changed(); break;
    case AKA_EVENT_SD_REMOVED: (void)aka_ui_error(ERROR_NO_SD); break;
    case AKA_EVENT_SD_ERROR:
        // A card that is still mounted is there: a write failed.
        if (!aka_extra_port_sd_mounted()) {
            (void)aka_ui_error(ERROR_NO_SD);
        }
        break;
    case AKA_EVENT_SD_MOUNTED: card_is_back(); break;
    case AKA_EVENT_AUDIO_FAULT:
        // Underruns are late data, not a fault of the DAC.
        if (((const aka_event_audio_fault_t *)data)->reason == AKA_AUDIO_FAULT_CLOCK_STOPPED) {
            (void)aka_ui_error(ERROR_DAC);
        }
        break;
    case AKA_EVENT_LOCK_CHANGED: set_locked(((const aka_event_lock_t *)data)->locked); break;
    case AKA_EVENT_LOCKED_KEY: refused_key(data); break;
    case AKA_EVENT_KEY: key_event(data); break;
    default: break;
    }
}

bool aka_extra_inject(const char *name)
{
    static const aka_event_batt_t battery = {.soc_percent = AKA_SOC_UNKNOWN};
    static const aka_event_charge_t charging = {.state = AKA_CHARGE_CHARGING};
    static const aka_event_charge_t discharging = {.state = AKA_CHARGE_DISCHARGING};
    static const aka_event_audio_fault_t fault = {.reason = AKA_AUDIO_FAULT_CLOCK_STOPPED};
    static const struct {
        const char *name;
        aka_event_id_t id;
        const void *data;
    } events[] = {
        {"batt_low", AKA_EVENT_BATT_LOW, &battery},
        {"batt_critical", AKA_EVENT_BATT_CRITICAL, &battery},
        {"charging", AKA_EVENT_CHARGE_CHANGED, &charging},
        {"discharging", AKA_EVENT_CHARGE_CHANGED, &discharging},
        {"sd_removed", AKA_EVENT_SD_REMOVED, NULL},
        {"sd_mounted", AKA_EVENT_SD_MOUNTED, NULL},
        {"dac_fault", AKA_EVENT_AUDIO_FAULT, &fault},
    };
    for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); i++) {
        if (strcmp(name, events[i].name) == 0) {
            aka_extra_event(events[i].id, events[i].data);
            return true;
        }
    }
    return false;
}
