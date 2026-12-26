// The main menu: the entries that components add with AKA_MENU_ITEM.
#include "aka_ui_priv.h"
#include "esp_log.h"

#define MENU_ROWS 5 // below the header
#define MENU_TITLE "MENU"

static const char *TAG = "ui";

// The registry does not change after boot, so it is read on the first visit.
static const aka_menu_item_t *entries[AKA_UI_MENU_MAX];
static const char *titles[AKA_UI_MENU_MAX];
static aka_list_t list;
static bool loaded;

static void on_enter(void)
{
    if (loaded) {
        return; // coming back keeps the selection
    }
    const int count = aka_menu_items(entries, AKA_UI_MENU_MAX);
    for (int i = 0; i < count; i++) {
        titles[i] = entries[i]->title;
    }
    list = aka_list_init(titles, count, MENU_ROWS, AKA_LCD_FONT_6X8);
    loaded = true;
}

static void open_selected(void)
{
    const int selected = aka_list_selected(list);
    if (selected < 0) {
        return;
    }
    const esp_err_t err = aka_ui_push(entries[selected]->screen);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "menu screen=%s rc=%s", entries[selected]->screen, esp_err_to_name(err));
    }
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        return list.count > 0;
    }
    if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH && list.count > 0) {
        open_selected();
        return true;
    }
    return false;
}

static void draw(void)
{
    aka_ui_header(0, MENU_TITLE, NULL);
    aka_list_draw(list, AKA_UI_ROW_PIXELS);
}

static const aka_screen_ops_t MENU_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(menu, MENU_OPS);
