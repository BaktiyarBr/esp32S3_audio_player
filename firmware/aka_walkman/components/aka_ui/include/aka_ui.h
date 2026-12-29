// The user interface: a stack of screens on the 84 x 48 LCD.
//
// A component adds a screen without any edit here:
//
//   static void draw(void) { aka_look_notice(AKA_LOOK_ICON_INFO, "About", ""); }
//   static const aka_screen_ops_t ops = {.draw = draw};
//   AKA_SCREEN(about, ops);
//   AKA_MENU_ITEM("About", about, 90);
//
// and lists aka_ui in its PRIV_REQUIRES. The looks' kit is in aka_look.h, the
// clock, the states and the list selection in aka_ui_widgets.h.
//
// One task draws and runs every screen callback, so a screen needs no lock for
// state that only its callbacks touch. Every other function here may be called
// from any task, a screen callback included. Navigation, toasts and popups take
// effect after the running callback returns.
//
// Navigation: the stack starts with the built-in screen "home", which the first
// real screen replaces (aka_ui_replace). The top screen gets every key event.
// An MX4 release that it does not handle goes back one screen, or opens the
// main menu from the first one. A held MX4 is the button lock and does neither.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_UI_STACK_MAX 8
#define AKA_UI_TEXT_BYTES 96 // of a toast or popup, with the terminator
#define AKA_UI_TOAST_MS 2000
#define AKA_UI_SLOW_DRAW_MS 20

typedef struct {
    // The screen became the visible one, or stopped being it. Both optional.
    void (*on_enter)(void);
    void (*on_leave)(void);
    // Returns true if it used the event. Optional.
    bool (*on_event)(const aka_event_key_t *key);
    // Draws the whole screen onto a cleared framebuffer (aka_look.h, aka_lcd.h).
    // Do not flush. Required.
    void (*draw)(void);
} aka_screen_ops_t;

// Registry node; only AKA_SCREEN creates these.
typedef struct aka_screen {
    const char *name;
    const aka_screen_ops_t *ops;
    struct aka_screen *next;
} aka_screen_t;

void aka_screen_register(aka_screen_t *screen);

#define AKA_SCREEN(name_, ops_)                                                  \
    static aka_screen_t aka_screen_node_##name_ = {.name = #name_, .ops = &(ops_)}; \
    __attribute__((constructor)) static void aka_screen_register_##name_(void)   \
    {                                                                            \
        aka_screen_register(&aka_screen_node_##name_);                           \
    }                                                                            \
    _Static_assert(sizeof(ops_) == sizeof(aka_screen_ops_t), "not screen ops")

// Registry node; only AKA_MENU_ITEM creates these.
typedef struct aka_menu_item {
    const char *title;
    const char *screen;
    int order;
    struct aka_menu_item *next;
} aka_menu_item_t;

void aka_menu_item_register(aka_menu_item_t *item);

#define AKA_MENU_ITEM_NODE(title_, screen_, order_, id_)                         \
    static aka_menu_item_t aka_menu_item_node_##id_ = {                          \
        .title = (title_), .screen = #screen_, .order = (order_)};               \
    __attribute__((constructor)) static void aka_menu_item_register_##id_(void)  \
    {                                                                            \
        aka_menu_item_register(&aka_menu_item_node_##id_);                       \
    }                                                                            \
    _Static_assert(sizeof(title_) > 1, "a menu entry needs a title")
#define AKA_MENU_ITEM_ID(title_, screen_, order_, id_) \
    AKA_MENU_ITEM_NODE(title_, screen_, order_, id_)

// An entry of the main menu (screen "menu") that opens the screen `screen_`.
// Entries are listed by ascending order, equal orders by title.
#define AKA_MENU_ITEM(title_, screen_, order_) \
    AKA_MENU_ITEM_ID(title_, screen_, order_, __COUNTER__)

// Navigation. `name` is a screen's name. ESP_ERR_NOT_FOUND: no such screen.
// ESP_ERR_INVALID_STATE: the UI is not running. ESP_ERR_TIMEOUT: it is stuck.

// Puts a screen on top of the stack.
esp_err_t aka_ui_push(const char *name);
// Swaps the top screen for this one.
esp_err_t aka_ui_replace(const char *name);
// Makes this screen the visible one: goes back to it if it is in the stack,
// else pushes it.
esp_err_t aka_ui_show(const char *name);
// Goes back one screen; does nothing on the first one.
esp_err_t aka_ui_pop(void);

// A message over the current screen for AKA_UI_TOAST_MS, longer if it has to
// scroll to its end. The text is UTF-8 and copied.
esp_err_t aka_ui_toast(const char *text);

// For a draw callback only: no toast covers the picture it is drawing. The
// toast is not dropped: it shows on a later picture if its time is not up. Only
// for what nothing may cover, a ringing alarm.
void aka_ui_no_toast(void);

// `selected`: true for select (knob push), false for back (MX4).
typedef void (*aka_popup_done_fn)(bool selected, void *ctx);

// A question with Yes (select) and No (back) that takes every key until one of
// the two, then calls `done` (may be NULL) in the UI task. A popup that
// replaces another one ends it with false. A line break in the text parts the
// large title from the line below it; without one the text is parted between
// words as it fits.
esp_err_t aka_ui_popup(const char *text, aka_popup_done_fn done, void *ctx);

// Something that a screen shows has changed: draw again.
void aka_ui_redraw(void);

// Whether the buttons are locked, for screens that show it.
bool aka_ui_locked(void);

// For aka_pm: whether the backlight shines, at full or dimmed. Lit until told.
void aka_ui_backlight_set(bool lit);
