// The update progress, error and locked screens. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_extra_priv.h"

#define HEADER_Y 8

#define TEXT_Y 17
#define TEXT_ROWS 2
#define BAR_X 2
#define BAR_Y 34
#define BAR_WIDTH 80
#define BAR_HEIGHT 7
#define BAR_INSIDE (BAR_WIDTH - 4)
#define PERCENT_Y 42

#define ONE_ROW_Y 26
#define CODE_Y 22
#define MESSAGE_Y 32
#define COLUMNS (AKA_LCD_WIDTH / 6)

#define BOX_X 14
#define BOX_Y 20
#define BOX_WIDTH 56
#define BOX_HEIGHT 16
#define BOX_ROW_Y (BOX_Y + 4)

// Used by the UI task only: the MX4 press was a long one, the lock gesture.
static bool mx4_long;

// Notes the MX4 release that the framework turns into "back".
static void note_back(const aka_event_key_t *key, aka_extra_screen_t screen)
{
    if (key->key != AKA_KEY_MX4) {
        return;
    }
    if (key->action == AKA_KEY_PRESS) {
        mx4_long = false;
    } else if (key->action == AKA_KEY_LONG) {
        mx4_long = true;
    } else if (key->action == AKA_KEY_RELEASE && !mx4_long) {
        aka_extra_dismissed(screen);
    }
}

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
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, "UPDATE", NULL);
    aka_extra_wrap(TEXT_Y, TEXT_ROWS, text);
    aka_lcd_rect(BAR_X, BAR_Y, BAR_WIDTH, BAR_HEIGHT, AKA_LCD_OUTLINE, true);
    const int filled = percent * BAR_INSIDE / 100;
    if (filled > 0) {
        aka_lcd_rect(BAR_X + 2, BAR_Y + 2, filled, BAR_HEIGHT - 4, AKA_LCD_FILLED, true);
    }
    char label[12];
    snprintf(label, sizeof(label), "%d%%", percent);
    aka_extra_center(PERCENT_Y, AKA_LCD_FONT_4X6, label);
}

static const char *message_of(const char *code)
{
    static const struct {
        const char *code;
        const char *message;
    } errors[] = {{"E01", "NO SD"}, {"E02", "DAC FAULT"}, {"E03", "UPDATE FAILED"}};
    for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
        if (strcmp(errors[i].code, code) == 0) {
            return errors[i].message;
        }
    }
    return NULL;
}

// "E01 NO SD" on one row, or on two if that is too long; "E?? <code>" for a
// code nobody knows.
static void draw_code(const char *code)
{
    const char *message = message_of(code);
    char row[32];
    if (message == NULL) {
        snprintf(row, sizeof(row), "E?? %s", code);
    } else {
        snprintf(row, sizeof(row), "%s %s", code, message);
    }
    if (message != NULL && strlen(row) > COLUMNS) {
        aka_extra_center(CODE_Y, AKA_LCD_FONT_6X8, code);
        aka_extra_center(MESSAGE_Y, AKA_LCD_FONT_6X8, message);
    } else {
        aka_extra_center(ONE_ROW_Y, AKA_LCD_FONT_6X8, row);
    }
}

static void draw_error(void)
{
    if (aka_extra_error_cleared()) {
        aka_extra_close(AKA_EXTRA_ERROR);
    }
    char code[AKA_EXTRA_CODE_BYTES];
    aka_extra_error_now(code);
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, "ERROR", NULL);
    draw_code(code);
}

static void draw_locked(void)
{
    if (!aka_extra_lock_notice_due()) {
        aka_extra_close(AKA_EXTRA_LOCKED);
    }
    aka_ui_status_bar();
    aka_lcd_rect(BOX_X, BOX_Y, BOX_WIDTH, BOX_HEIGHT, AKA_LCD_OUTLINE, true);
    aka_ui_icon(BOX_X + 4, BOX_ROW_Y, AKA_ICON_LOCK);
    aka_lcd_text(BOX_X + 16, BOX_ROW_Y, AKA_LCD_FONT_6X8, "LOCKED");
}

static void progress_enter(void)
{
    aka_extra_shown(AKA_EXTRA_PROGRESS, true);
}

static bool progress_event(const aka_event_key_t *key)
{
    note_back(key, AKA_EXTRA_PROGRESS);
    return false;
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
    note_back(key, AKA_EXTRA_ERROR);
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
    .on_event = progress_event,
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
