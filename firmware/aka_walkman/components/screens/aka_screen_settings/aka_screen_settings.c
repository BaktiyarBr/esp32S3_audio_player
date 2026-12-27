// The settings menu: the rows that components add with AKA_SETTING_ITEM. A push
// on a number starts changing it with the knob; each notch applies and saves.
// Plain C, tested on the host.
#include <string.h>

#include "aka_konami.h"
#include "aka_screen_settings_priv.h"
#include "aka_str.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define ROWS_MAX 32
#define ROWS_SHOWN 5 // below the header
#define CELL_WIDTH 6
#define VALUE_BYTES 24
#define VALUE_CHARS 7
#define SCROLLBAR_X (AKA_LCD_WIDTH - 1)
#define WIDTH_WITH_BAR (AKA_LCD_WIDTH - 2)
#define THUMB_MIN_PIXELS 3
#define ABOUT_NAME_Y 12
#define ABOUT_LABEL_Y 24
#define ABOUT_VERSION_Y 33
#define ABOUT_IDF_Y 41
#define SECRET_SCREEN "animation" // may be left out of the build

static const char *TAG = "settings";

// The built-in rows; other components add theirs.
AKA_SETTING_ITEM(volume, "settings.volume", 10);
AKA_SETTING_ITEM(eq_preset, "settings.eq", 20);
AKA_SETTING_ITEM(gain, "settings.gain", 30);
AKA_SETTING_ITEM(rg, "settings.rg", 40);
AKA_SETTING_ITEM(backlight, "settings.backlight", 50);
AKA_SETTING_ITEM(contrast, "settings.contrast", 60);
AKA_SETTING_ITEM(autooff, "settings.autooff", 70);
AKA_SETTING_ITEM(resume, "settings.resume", 80);
AKA_SETTING_ITEM(gapless, "settings.gapless", 90);
AKA_SETTING_ITEM(settings_about, "settings.about", 900);
AKA_SETTING_ITEM(factory_reset, "settings.reset", 910);

// State of the UI task only.
static const aka_setting_item_t *rows[ROWS_MAX];
static const char *labels[ROWS_MAX];
static aka_list_t list;
static bool loaded;
static bool editing;
static bool mx4_held;

static void on_enter(void)
{
    editing = false;
    aka_screen_settings_port_watch(true);
    if (loaded) {
        return; // coming back keeps the selection
    }
    const int count = aka_settings_items(rows, ROWS_MAX);
    for (int i = 0; i < count; i++) {
        labels[i] = rows[i]->label;
    }
    list = aka_list_init(labels, count, ROWS_SHOWN, AKA_LCD_FONT_6X8);
    loaded = true;
}

static void on_leave(void)
{
    editing = false;
    aka_screen_settings_port_watch(false);
    aka_screen_settings_port_log_stack();
}

static void change(const aka_setting_t *setting, int32_t value)
{
    const esp_err_t err = aka_settings_set_int(setting->key, value);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "menu key=%s rc=%s", setting->key, esp_err_to_name(err));
        (void)aka_ui_toast(aka_str("settings.failed")); // a lost one is logged
    }
}

static void reset_failed(void)
{
    (void)aka_ui_toast(aka_str("settings.reset_failed")); // a lost one is logged
}

static void confirmed(bool selected, void *ctx)
{
    (void)ctx;
    if (!selected) {
        return;
    }
    const esp_err_t err = aka_settings_request_reset(reset_failed);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "reset failed rc=%s", esp_err_to_name(err));
        reset_failed();
    }
}

static void open_target(const char *target)
{
    esp_err_t err;
    if (strcmp(target, AKA_SCREEN_SETTINGS_RESET) == 0) {
        err = aka_ui_popup(aka_str("settings.confirm"), confirmed, NULL);
    } else {
        err = aka_ui_push(target);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "menu screen=%s rc=%s", target, esp_err_to_name(err));
    }
}

static void select_row(const char *target)
{
    const aka_setting_t *setting = aka_settings_find(target);
    if (setting == NULL) {
        open_target(target);
        return;
    }
    int32_t value = 0;
    if ((setting->flags & AKA_SETTING_SECRET)
        || aka_settings_get_int(target, &value) != ESP_OK) {
        return; // a text or a secret is changed on the console
    }
    if (setting->type == AKA_SETTING_BOOL) {
        change(setting, value == 0);
    } else {
        editing = true;
    }
}

static bool push(const aka_event_key_t *key)
{
    return key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH;
}

// While a number is being changed: the knob changes it, push or MX4 ends that.
static bool edit_event(const aka_event_key_t *key, const char *target)
{
    const aka_setting_t *setting = aka_settings_find(target);
    const int steps = aka_list_steps(key);
    int32_t value = 0;
    if (steps != 0 && setting != NULL && aka_settings_get_int(target, &value) == ESP_OK) {
        const int32_t next = aka_screen_settings_step(setting, value, steps);
        if (next != value) {
            change(setting, next);
        }
        return true;
    }
    if (push(key)) {
        editing = false;
        return true;
    }
    if (key->key == AKA_KEY_MX4 && key->action == AKA_KEY_RELEASE && !mx4_held) {
        editing = false;
        return true;
    }
    return false;
}

static bool on_event(const aka_event_key_t *key)
{
    // A held MX4 is the button lock: its release must not end anything.
    if (key->key == AKA_KEY_MX4 && key->action != AKA_KEY_RELEASE) {
        mx4_held = key->action == AKA_KEY_LONG;
    }
    const int selected = aka_list_selected(list);
    if (selected < 0) {
        return false;
    }
    if (editing) {
        return edit_event(key, rows[selected]->target);
    }
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        return true;
    }
    if (push(key)) {
        select_row(rows[selected]->target);
        return true;
    }
    return false;
}

// Characters, not bytes: a text of another language is UTF-8.
static int characters(const char *text)
{
    int count = 0;
    for (; *text != '\0'; text++) {
        count += ((unsigned char)*text & 0xC0) != 0x80;
    }
    return count;
}

// Cuts `text` to `max` whole characters.
static void cut(char *text, int max)
{
    int count = 0;
    for (char *at = text; *at != '\0'; at++) {
        if (((unsigned char)*at & 0xC0) != 0x80 && ++count > max) {
            *at = '\0';
            return;
        }
    }
}

// The label at the left, the value at the right edge.
static void draw_row(int index, int y, int width)
{
    static char value[VALUE_BYTES];
    const bool selected = index == list.selected;
    aka_lcd_text(0, y, AKA_LCD_FONT_6X8, aka_str(rows[index]->label));
    aka_screen_settings_value(rows[index]->target, value, sizeof(value));
    cut(value, VALUE_CHARS);
    const int value_width = characters(value) * CELL_WIDTH;
    if (value_width > 0) {
        aka_lcd_rect(width - value_width - 1, y, value_width + 1, AKA_UI_ROW_PIXELS,
                     AKA_LCD_FILLED, false);
        aka_lcd_text(width - value_width, y, AKA_LCD_FONT_6X8, value);
    }
    if (!selected) {
        return;
    }
    if (editing) { // only the value, to say that the knob now changes it
        aka_lcd_invert_rect(width - value_width - 1, y, value_width + 1, AKA_UI_ROW_PIXELS);
    } else {
        aka_lcd_invert_rect(0, y, width, AKA_UI_ROW_PIXELS);
    }
}

static void draw_scrollbar(void)
{
    const int height = ROWS_SHOWN * AKA_UI_ROW_PIXELS;
    int thumb = height * ROWS_SHOWN / list.count;
    thumb = thumb < THUMB_MIN_PIXELS ? THUMB_MIN_PIXELS : thumb;
    const int top = (height - thumb) * list.selected / (list.count - 1);
    aka_lcd_rect(SCROLLBAR_X - 1, AKA_UI_ROW_PIXELS, 2, height, AKA_LCD_FILLED, false);
    aka_lcd_rect(SCROLLBAR_X, AKA_UI_ROW_PIXELS + top, 1, thumb, AKA_LCD_FILLED, true);
}

static void draw(void)
{
    aka_ui_header(0, aka_str("settings.title"), NULL);
    const bool overflows = list.count > ROWS_SHOWN;
    const int width = overflows ? WIDTH_WITH_BAR : AKA_LCD_WIDTH;
    for (int row = 0; row < ROWS_SHOWN && list.first + row < list.count; row++) {
        draw_row(list.first + row, (row + 1) * AKA_UI_ROW_PIXELS, width);
    }
    if (overflows) {
        draw_scrollbar();
    }
}

static const aka_screen_ops_t SETTINGS_OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(settings, SETTINGS_OPS);
AKA_MENU_ITEM_ID("Settings", settings, 80, settings);

// The entry is registered before the language is read.
void aka_screen_settings_translate(void)
{
    aka_menu_item_node_settings.title = aka_str("settings.menu");
}

static void draw_about(void)
{
    aka_ui_header(0, aka_str("about.title"), NULL);
    aka_lcd_text(0, ABOUT_NAME_Y, AKA_LCD_FONT_6X8, aka_str("about.name"));
    aka_lcd_text(0, ABOUT_LABEL_Y, AKA_LCD_FONT_6X8, aka_str("about.firmware"));
    aka_lcd_text(0, ABOUT_VERSION_Y, AKA_LCD_FONT_4X6, aka_screen_settings_port_version());
    aka_lcd_text(0, ABOUT_IDF_Y, AKA_LCD_FONT_4X6, aka_screen_settings_port_idf());
}

// UI task only.
static aka_konami_t konami;

static void about_enter(void)
{
    konami = (aka_konami_t){0};
}

static bool about_event(const aka_event_key_t *key)
{
    konami = aka_konami_key(konami, key);
    if (aka_konami_done(konami)) {
        konami = (aka_konami_t){0};
        const esp_err_t err = aka_ui_push(SECRET_SCREEN);
        if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
            ESP_LOGE(TAG, "screen=%s rc=%s", SECRET_SCREEN, esp_err_to_name(err));
        }
    }
    return false; // MX4 still goes back
}

static const aka_screen_ops_t ABOUT_OPS = {
    .on_enter = about_enter,
    .on_event = about_event,
    .draw = draw_about,
};

AKA_SCREEN(settings_about, ABOUT_OPS);
