// The update progress, error and locked screens. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_extra_priv.h"
#include "aka_look.h"

typedef struct {
    const char *code;
    aka_look_icon_t icon;
    const char *title;
    const char *text; // the code and what to do
} error_t;

static const error_t ERRORS[] = {
    {"E01", AKA_LOOK_ICON_SOURCES, "No card", "E01 Put an SD card in"},
    {"E02", AKA_LOOK_ICON_INFO, "DAC fault", "E02 Turn off and on"},
    {"E03", AKA_LOOK_ICON_UPDATE, "Update failed", "E03 Try again"},
};

// Used by the UI task only.
static uint32_t progress_since_ms;

static void draw_progress(void)
{
    char text[AKA_EXTRA_PROGRESS_BYTES];
    const int percent = aka_extra_progress_now(text);
    if (aka_extra_progress_over()) {
        // Not yet: the ticker draws this screen again.
        if (aka_extra_error_settled()) {
            aka_extra_close(AKA_EXTRA_PROGRESS);
        }
    }
    aka_extra_progress_draw(text[0] != '\0' ? text : "Updating", "Keep it on", percent,
                            progress_since_ms);
}

static const error_t *error_of(const char *code)
{
    for (size_t i = 0; i < sizeof(ERRORS) / sizeof(ERRORS[0]); i++) {
        if (strcmp(ERRORS[i].code, code) == 0) {
            return &ERRORS[i];
        }
    }
    return NULL;
}

static void draw_error(void)
{
    if (aka_extra_error_cleared()) {
        aka_extra_close(AKA_EXTRA_ERROR);
    }
    char code[AKA_EXTRA_CODE_BYTES];
    aka_extra_error_now(code);
    const error_t *known = error_of(code);
    if (known != NULL) {
        aka_look_notice(known->icon, known->title, known->text);
        return;
    }
    char text[AKA_EXTRA_CODE_BYTES + 4];
    snprintf(text, sizeof(text), "E?? %s", code);
    aka_look_notice(AKA_LOOK_ICON_INFO, "Error", text);
}

static void draw_locked(void)
{
    if (!aka_extra_lock_notice_due()) {
        aka_extra_close(AKA_EXTRA_LOCKED);
    }
    aka_look_toast("Locked");
}

static void progress_enter(void)
{
    progress_since_ms = aka_extra_port_now_ms();
    aka_extra_shown(AKA_EXTRA_PROGRESS, true);
}

static void progress_leave(void)
{
    aka_extra_shown(AKA_EXTRA_PROGRESS, false);
}

static void error_enter(void)
{
    aka_extra_error_on_screen();
    aka_extra_shown(AKA_EXTRA_ERROR, true);
}

static bool error_event(const aka_event_key_t *key)
{
    return aka_extra_close_on_select(key, AKA_EXTRA_ERROR);
}

static void error_leave(void)
{
    aka_extra_shown(AKA_EXTRA_ERROR, false);
}

static void locked_enter(void)
{
    aka_extra_shown(AKA_EXTRA_LOCKED, true);
}

static void locked_leave(void)
{
    aka_extra_shown(AKA_EXTRA_LOCKED, false);
}

static const aka_screen_ops_t PROGRESS_OPS = {
    .on_enter = progress_enter,
    .on_leave = progress_leave,
    .draw = draw_progress,
};

static const aka_screen_ops_t ERROR_OPS = {
    .on_enter = error_enter,
    .on_leave = error_leave,
    .on_event = error_event,
    .draw = draw_error,
};

static const aka_screen_ops_t LOCKED_OPS = {
    .on_enter = locked_enter,
    .on_leave = locked_leave,
    .draw = draw_locked,
};

AKA_SCREEN(progress, PROGRESS_OPS);
AKA_SCREEN(error, ERROR_OPS);
AKA_SCREEN(locked, LOCKED_OPS);
