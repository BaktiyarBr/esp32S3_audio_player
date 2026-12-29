// The screen stack, key routing, overlays and drawing. Plain C, tested on the
// host.
#include <string.h>

#include "aka_look_priv.h"
#include "aka_ui_priv.h"
#include "esp_log.h"

#define HOME_SCREEN "home"
#define MENU_SCREEN "menu"
#define HOME_TITLE "aka_walkman"
#define HOME_TITLE_Y 20

static const char *TAG = "ui";

// Of the draw that is running: what it asked for with aka_ui_redraw_in().
static uint32_t frame_redraw_ms = AKA_UI_NO_DEADLINE;
static bool frame_no_toast; // it called aka_ui_no_toast()

// The first screen until a real one replaces it.
static void home_draw(void)
{
    aka_ui_status_bar();
    const int width = (int)strlen(HOME_TITLE) * aka_ui_cell_width(AKA_LCD_FONT_6X8);
    aka_lcd_text((AKA_LCD_WIDTH - width) / 2, HOME_TITLE_Y, AKA_LCD_FONT_6X8, HOME_TITLE);
}

static const aka_screen_ops_t HOME_OPS = {.draw = home_draw};
AKA_SCREEN(home, HOME_OPS);

uint32_t aka_ui_now_ms(void)
{
    return aka_ui_port_now_ms();
}

void aka_ui_redraw_in(uint32_t ms)
{
    frame_redraw_ms = ms < frame_redraw_ms ? ms : frame_redraw_ms;
}

void aka_ui_no_toast(void)
{
    frame_no_toast = true;
}

static const aka_screen_t *top_of(const aka_ui_t *ui)
{
    return ui->stack[ui->depth - 1];
}

static void enter(const aka_screen_t *screen)
{
    ESP_LOGI(TAG, "screen=%s", screen->name);
    if (screen->ops->on_enter != NULL) {
        screen->ops->on_enter();
    }
}

// Tells the screens if the visible one changed from `before` to `after`.
static aka_ui_t changed_from(aka_ui_t before, aka_ui_t after)
{
    const aka_screen_t *old_top = top_of(&before);
    const aka_screen_t *new_top = top_of(&after);
    if (old_top == new_top) {
        return after;
    }
    if (old_top->ops->on_leave != NULL) {
        old_top->ops->on_leave();
    }
    aka_look_screen_changed();
    enter(new_top);
    after.dirty = true;
    after.redraw_pending = false; // asked for by the screen that is gone
    return after;
}

static aka_ui_t push(aka_ui_t ui, const aka_screen_t *screen)
{
    if (ui.depth >= AKA_UI_STACK_MAX) {
        ESP_LOGE(TAG, "stack full, screen=%s not shown", screen->name);
        return ui;
    }
    aka_ui_t next = ui;
    next.stack[next.depth++] = screen;
    return changed_from(ui, next);
}

static aka_ui_t replace(aka_ui_t ui, const aka_screen_t *screen)
{
    aka_ui_t next = ui;
    next.stack[next.depth - 1] = screen;
    return changed_from(ui, next);
}

static aka_ui_t show(aka_ui_t ui, const aka_screen_t *screen)
{
    for (int i = ui.depth - 1; i >= 0; i--) {
        if (ui.stack[i] == screen) {
            aka_ui_t next = ui;
            next.depth = i + 1;
            return changed_from(ui, next);
        }
    }
    return push(ui, screen);
}

static aka_ui_t pop(aka_ui_t ui)
{
    if (ui.depth <= 1) {
        return ui;
    }
    aka_ui_t next = ui;
    next.depth--;
    return changed_from(ui, next);
}

// MX4 nobody used: one screen back, or from the first screen into the menu.
static aka_ui_t back(aka_ui_t ui)
{
    if (ui.depth > 1) {
        return pop(ui);
    }
    const aka_screen_t *menu = aka_screen_find(MENU_SCREEN);
    return menu != NULL && menu != top_of(&ui) ? push(ui, menu) : ui;
}

static aka_ui_t close_popup(aka_ui_t ui, bool selected)
{
    const aka_ui_popup_t popup = ui.popup;
    ui.popup = (aka_ui_popup_t){0};
    ui.dirty = true;
    if (popup.done != NULL) {
        popup.done(selected, popup.ctx);
    }
    return ui;
}

static aka_ui_t key(aka_ui_t ui, const aka_event_key_t *event)
{
    // A release ends a short press of MX4; after a long one it is the button
    // lock, which must not navigate.
    bool back_key = false;
    if (event->key == AKA_KEY_MX4) {
        if (event->action == AKA_KEY_PRESS) {
            ui.mx4_held = false;
        } else if (event->action == AKA_KEY_LONG) {
            ui.mx4_held = true;
        } else if (event->action == AKA_KEY_RELEASE) {
            back_key = !ui.mx4_held;
            ui.mx4_held = false;
        }
    }

    if (ui.popup.shown) {
        const bool select = event->key == AKA_KEY_ENC && event->action == AKA_KEY_PUSH;
        return select || back_key ? close_popup(ui, select) : ui;
    }
    const aka_screen_t *screen = top_of(&ui);
    if (screen->ops->on_event != NULL && screen->ops->on_event(event)) {
        ui.dirty = true;
        return ui;
    }
    return back_key ? back(ui) : ui;
}

static aka_ui_t open_toast(aka_ui_t ui, const char *text)
{
    ui.toast = (aka_ui_toast_t){.shown = true, .start_ms = aka_ui_port_now_ms()};
    aka_ui_copy_text(ui.toast.text, sizeof(ui.toast.text), text);
    ui.toast.until_ms = ui.toast.start_ms + aka_look_toast_ms(ui.toast.text);
    ui.dirty = true;
    ESP_LOGI(TAG, "toast %s", ui.toast.text);
    return ui;
}

static aka_ui_t open_popup(aka_ui_t ui, const aka_ui_msg_t *msg)
{
    if (ui.popup.shown) {
        ui = close_popup(ui, false);
    }
    ui.popup = (aka_ui_popup_t){.shown = true, .done = msg->done, .ctx = msg->ctx};
    aka_ui_copy_text(ui.popup.text, sizeof(ui.popup.text), msg->text);
    ui.dirty = true;
    return ui;
}

aka_ui_t aka_ui_core_init(uint32_t now_ms)
{
    aka_ui_t ui = {.depth = 1, .dirty = true, .next_battery_ms = now_ms};
    ui.stack[0] = aka_screen_find(HOME_SCREEN);
    return ui;
}

aka_ui_t aka_ui_core_message(aka_ui_t ui, const aka_ui_msg_t *msg)
{
    switch (msg->type) {
    case AKA_UI_MSG_KEY: return key(ui, &msg->key);
    case AKA_UI_MSG_PUSH: return push(ui, msg->screen);
    case AKA_UI_MSG_REPLACE: return replace(ui, msg->screen);
    case AKA_UI_MSG_SHOW: return show(ui, msg->screen);
    case AKA_UI_MSG_POP: return pop(ui);
    case AKA_UI_MSG_TOAST: return open_toast(ui, msg->text);
    case AKA_UI_MSG_POPUP: return open_popup(ui, msg);
    case AKA_UI_MSG_REDRAW:
    case AKA_UI_MSG_SYNC: return ui; // the tick after it draws; the task answers a SYNC
    }
    return ui;
}

static bool due(uint32_t now_ms, uint32_t at_ms)
{
    return (int32_t)(now_ms - at_ms) >= 0;
}

static bool status_differs(const aka_ui_status_t *a, const aka_ui_status_t *b)
{
    return a->icons != b->icons || a->source != b->source
           || a->battery_percent != b->battery_percent || a->charging != b->charging;
}

static aka_ui_t render(aka_ui_t ui)
{
    const uint32_t start = aka_ui_port_now_ms();
    frame_redraw_ms = AKA_UI_NO_DEADLINE;
    frame_no_toast = false;
    ui.drawn_status = aka_ui_status_now();

    aka_lcd_clear();
    aka_look_frame_begin();
    top_of(&ui)->ops->draw();
    if (ui.popup.shown) {
        aka_ui_popup_draw(ui.popup.text);
    }
    if (ui.toast.shown && !frame_no_toast) {
        aka_ui_toast_draw(ui.toast.text, ui.toast.start_ms);
    }
    // A failed transfer is logged by the display driver, which sends the whole
    // frame again next time.
    (void)aka_lcd_flush();

    const uint32_t took_ms = aka_ui_port_now_ms() - start;
    if (took_ms > AKA_UI_SLOW_DRAW_MS) {
        ESP_LOGW(TAG, "slow draw ms=%u", (unsigned)took_ms);
    }
    ui.dirty = false;
    ui.redraw_pending = frame_redraw_ms != AKA_UI_NO_DEADLINE;
    ui.redraw_at_ms = ui.redraw_pending ? start + frame_redraw_ms : 0;
    return ui;
}

aka_ui_t aka_ui_core_tick(aka_ui_t ui)
{
    const uint32_t now = aka_ui_port_now_ms();
    if (ui.toast.shown && due(now, ui.toast.until_ms)) {
        ui.toast = (aka_ui_toast_t){0};
        ui.dirty = true;
    }
    if (ui.redraw_pending && due(now, ui.redraw_at_ms)) {
        ui.dirty = true;
    }
    if (aka_ui_take_redraw()) {
        ui.dirty = true;
    }
    if (due(now, ui.next_battery_ms)) {
        const aka_ui_status_t status = aka_ui_status_now();
        ui.dirty = ui.dirty || status_differs(&status, &ui.drawn_status);
        ui.next_battery_ms = now + AKA_UI_BATTERY_POLL_MS;
    }
    return ui.dirty ? render(ui) : ui;
}

static uint32_t until(uint32_t now_ms, uint32_t at_ms)
{
    return due(now_ms, at_ms) ? 0 : at_ms - now_ms;
}

static uint32_t smaller(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

uint32_t aka_ui_core_wait_ms(const aka_ui_t *ui)
{
    if (ui->dirty) {
        return 0;
    }
    const uint32_t now = aka_ui_port_now_ms();
    uint32_t wait = until(now, ui->next_battery_ms);
    if (ui->toast.shown) {
        wait = smaller(wait, until(now, ui->toast.until_ms));
    }
    if (ui->redraw_pending) {
        wait = smaller(wait, until(now, ui->redraw_at_ms));
    }
    return wait;
}
