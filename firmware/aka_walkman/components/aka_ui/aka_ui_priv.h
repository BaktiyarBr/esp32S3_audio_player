// Parts of aka_ui that only this component and its tests use. Everything but
// aka_ui_task.c is plain C, tested on the host; it reaches the rest of the
// firmware only through the aka_ui_port_* functions.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_lcd_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define AKA_UI_MARQUEE_PAUSE_MS 1000
#define AKA_UI_MARQUEE_STEP_MS 100 // per pixel
#define AKA_UI_BATTERY_POLL_MS 1000
#define AKA_UI_NO_DEADLINE UINT32_MAX
#define AKA_UI_MENU_MAX 32

// Text (aka_ui_text.c)

// Bytes of the first character, as aka_lcd_text() counts it.
size_t aka_ui_char_bytes(const char *text);
// Characters in the text, as aka_lcd_text() draws it.
int aka_ui_chars(const char *text);
// Copies as many whole characters as fit into `size` bytes with the terminator.
void aka_ui_copy_text(char *out, size_t size, const char *text);
int aka_ui_cell_width(aka_lcd_font_t font);
int aka_ui_cell_height(aka_lcd_font_t font);
// Draws text cut to [x, x + width), its first `skip` pixels left out. The rest
// of the box is cleared.
void aka_ui_text_box(int x, int y, int width, aka_lcd_font_t font, const char *text, int skip);

// Marquee (aka_ui_marquee.c)

typedef struct {
    int offset;       // pixels scrolled
    uint32_t next_ms; // until the offset changes; AKA_UI_NO_DEADLINE: never
} aka_marquee_step_t;

aka_marquee_step_t aka_marquee_at(int text_width, int box_width, uint32_t elapsed_ms);

// Status bar (aka_ui_status.c)

typedef struct {
    uint32_t icons; // bit n: icon n is on
    aka_icon_t source;
    int battery_percent; // or AKA_SOC_UNKNOWN
    bool charging;
} aka_ui_status_t;

// What the status bar shows now.
aka_ui_status_t aka_ui_status_now(void);
void aka_ui_status_draw(const aka_ui_status_t *status);

// Frame (aka_ui_core.c): valid while the UI draws.

uint32_t aka_ui_now_ms(void);
// Asks for another draw `ms` after the current one.
void aka_ui_redraw_in(uint32_t ms);

// Overlays (aka_ui_overlay.c)

void aka_ui_toast_draw(const char *text);
void aka_ui_popup_draw(const char *text);

// Registries (aka_ui_registry.c)

const aka_screen_t *aka_screen_find(const char *name);
// The menu entries in menu order; returns how many of them fit into `items`.
int aka_menu_items(const aka_menu_item_t **items, int max);

// Core (aka_ui_core.c): the screen stack, key routing, overlays and drawing. It
// has one owner, the UI task.

typedef enum {
    AKA_UI_MSG_KEY,
    AKA_UI_MSG_PUSH,
    AKA_UI_MSG_REPLACE,
    AKA_UI_MSG_SHOW,
    AKA_UI_MSG_POP,
    AKA_UI_MSG_TOAST,
    AKA_UI_MSG_POPUP,
    AKA_UI_MSG_REDRAW, // only wakes the task
    AKA_UI_MSG_SYNC,   // ctx: whom to tell once all before it is on screen
} aka_ui_msg_type_t;

typedef struct {
    aka_ui_msg_type_t type;
    aka_event_key_t key;
    const aka_screen_t *screen;
    aka_popup_done_fn done;
    void *ctx;
    char text[AKA_UI_TEXT_BYTES];
} aka_ui_msg_t;

typedef struct {
    bool shown;
    uint32_t until_ms;
    char text[AKA_UI_TEXT_BYTES];
} aka_ui_toast_t;

typedef struct {
    bool shown;
    aka_popup_done_fn done;
    void *ctx;
    char text[AKA_UI_TEXT_BYTES];
} aka_ui_popup_t;

typedef struct {
    const aka_screen_t *stack[AKA_UI_STACK_MAX];
    int depth;
    aka_ui_toast_t toast;
    aka_ui_popup_t popup;
    bool mx4_held; // the current MX4 press was a long one
    bool dirty;
    uint32_t redraw_at_ms; // asked for by the last draw
    bool redraw_pending;
    uint32_t next_battery_ms;
    aka_ui_status_t drawn_status;
} aka_ui_t;

// Starts with the home screen on the stack.
aka_ui_t aka_ui_core_init(uint32_t now_ms);
aka_ui_t aka_ui_core_message(aka_ui_t ui, const aka_ui_msg_t *msg);
// Ends what has timed out and draws if something changed.
aka_ui_t aka_ui_core_tick(aka_ui_t ui);
// Time until aka_ui_core_tick() has work again.
uint32_t aka_ui_core_wait_ms(const aka_ui_t *ui);

// API (aka_ui_api.c)

// Whether aka_ui_redraw() was called since the last time, and forgets it.
bool aka_ui_take_redraw(void);
// Sends a message and waits until the UI has handled and drawn it.
esp_err_t aka_ui_send_and_wait(const aka_ui_msg_t *msg);

// Hardware and RTOS (aka_ui_task.c, faked by the host tests)

// Puts a message into the UI task's queue.
esp_err_t aka_ui_port_send(const aka_ui_msg_t *msg);
// Returns once the UI task has handled everything sent before.
esp_err_t aka_ui_port_sync(void);
uint32_t aka_ui_port_now_ms(void);
void aka_ui_port_battery(int *percent, bool *charging);
