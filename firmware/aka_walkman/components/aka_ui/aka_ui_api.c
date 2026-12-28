// The public functions that any task calls. They only send messages to the UI
// task or set atomic values. Plain C, tested on the host.
#include <stdatomic.h>

#include "aka_look.h"
#include "aka_ui_priv.h"

static atomic_uint status_icons; // bit n: icon n is on
static atomic_int status_source = AKA_ICON_NOTE;
static atomic_bool redraw_wanted;
static atomic_int look = AKA_LOOK_CASSETTE;
static atomic_int motion = AKA_MOTION_AUTO;
static atomic_bool backlit = true;
static atomic_bool buttons_locked;

_Static_assert(AKA_ICON_COUNT <= 32, "one bit per icon");

void aka_ui_redraw(void)
{
    atomic_store(&redraw_wanted, true);
    // Only wakes the task: with a full queue it is awake anyway, and before it
    // runs the first draw is still to come.
    const aka_ui_msg_t msg = {.type = AKA_UI_MSG_REDRAW};
    (void)aka_ui_port_send(&msg);
}

bool aka_ui_take_redraw(void)
{
    return atomic_exchange(&redraw_wanted, false);
}

void aka_ui_status_set(aka_icon_t icon, bool on)
{
    if ((unsigned)icon >= AKA_ICON_COUNT) {
        return;
    }
    const unsigned bit = 1u << icon;
    const unsigned before = on ? atomic_fetch_or(&status_icons, bit)
                               : atomic_fetch_and(&status_icons, ~bit);
    if (((before & bit) != 0) != on) {
        aka_ui_redraw();
    }
}

void aka_ui_status_source(aka_icon_t icon)
{
    if ((unsigned)icon >= AKA_ICON_COUNT) {
        return;
    }
    if (atomic_exchange(&status_source, (int)icon) != (int)icon) {
        aka_ui_redraw();
    }
}

aka_ui_status_t aka_ui_status_now(void)
{
    aka_ui_status_t status = {
        .icons = atomic_load(&status_icons),
        .source = (aka_icon_t)atomic_load(&status_source),
    };
    aka_ui_port_battery(&status.battery_percent, &status.charging);
    return status;
}

static esp_err_t navigate(aka_ui_msg_type_t type, const char *name)
{
    if (name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const aka_screen_t *screen = aka_screen_find(name);
    if (screen == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    const aka_ui_msg_t msg = {.type = type, .screen = screen};
    return aka_ui_port_send(&msg);
}

esp_err_t aka_ui_push(const char *name)
{
    return navigate(AKA_UI_MSG_PUSH, name);
}

esp_err_t aka_ui_replace(const char *name)
{
    return navigate(AKA_UI_MSG_REPLACE, name);
}

esp_err_t aka_ui_show(const char *name)
{
    return navigate(AKA_UI_MSG_SHOW, name);
}

esp_err_t aka_ui_pop(void)
{
    const aka_ui_msg_t msg = {.type = AKA_UI_MSG_POP};
    return aka_ui_port_send(&msg);
}

esp_err_t aka_ui_toast(const char *text)
{
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_ui_msg_t msg = {.type = AKA_UI_MSG_TOAST};
    aka_ui_copy_text(msg.text, sizeof(msg.text), text);
    return aka_ui_port_send(&msg);
}

esp_err_t aka_ui_popup(const char *text, aka_popup_done_fn done, void *ctx)
{
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_ui_msg_t msg = {.type = AKA_UI_MSG_POPUP, .done = done, .ctx = ctx};
    aka_ui_copy_text(msg.text, sizeof(msg.text), text);
    return aka_ui_port_send(&msg);
}

esp_err_t aka_ui_send_and_wait(const aka_ui_msg_t *msg)
{
    const esp_err_t err = aka_ui_port_send(msg);
    return err == ESP_OK ? aka_ui_port_sync() : err;
}

// Stores a new value and draws again if it is one.
static void change(atomic_int *state, int value)
{
    if (atomic_exchange(state, value) != value) {
        aka_ui_redraw();
    }
}

static void change_flag(atomic_bool *state, bool value)
{
    if (atomic_exchange(state, value) != value) {
        aka_ui_redraw();
    }
}

aka_look_t aka_look(void)
{
    return (aka_look_t)atomic_load(&look);
}

void aka_look_set(aka_look_t chosen)
{
    change(&look, chosen == AKA_LOOK_LOUD ? AKA_LOOK_LOUD : AKA_LOOK_CASSETTE);
}

void aka_look_motion_set(aka_motion_t chosen)
{
    change(&motion,
           chosen == AKA_MOTION_ON || chosen == AKA_MOTION_OFF ? (int)chosen : AKA_MOTION_AUTO);
}

bool aka_ui_may_move(void)
{
    const int chosen = atomic_load(&motion);
    return chosen == AKA_MOTION_AUTO ? atomic_load(&backlit) : chosen == AKA_MOTION_ON;
}

void aka_ui_backlight_set(bool lit)
{
    change_flag(&backlit, lit);
}

bool aka_ui_locked(void)
{
    return atomic_load(&buttons_locked);
}

void aka_ui_lock_set(bool locked)
{
    change_flag(&buttons_locked, locked);
}
