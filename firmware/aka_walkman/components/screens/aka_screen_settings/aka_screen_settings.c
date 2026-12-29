// The settings menu: the rows that components add with AKA_SETTING_ITEM. A push
// on a number starts changing it with the knob; each notch applies and saves.
// The look and the motion of all screens are chosen here. Plain C, tested on the
// host.
#include <string.h>

#include "aka_konami.h"
#include "aka_look.h"
#include "aka_screen_settings_priv.h"
#include "aka_str.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define ROWS_MAX 32
#define VALUE_BYTES 96 // a longer text is cut; the screen scrolls what it gets
#define SECRET_SCREEN "animation" // may be left out of the build
#define ABOUT_ROWS 3

static const char *TAG = "settings";

AKA_SETTING(look, INT, AKA_LOOK_CASSETTE, AKA_LOOK_CASSETTE, AKA_LOOK_LOUD, 0);
AKA_SETTING(motion, INT, AKA_MOTION_AUTO, AKA_MOTION_AUTO, AKA_MOTION_OFF, 0);

// The built-in rows; other components add theirs.
AKA_SETTING_ITEM(look, "settings.look", 1);
AKA_SETTING_ITEM(motion, "settings.motion", 2);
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
    list = aka_list_init(labels, count, 1, AKA_LCD_FONT_6X8); // holds the selection
    loaded = true;
}

static void on_leave(void)
{
    editing = false;
    aka_screen_settings_port_watch(false);
    aka_screen_settings_port_log_stack();
}

void aka_screen_settings_apply_looks(void)
{
    int32_t value = 0;
    if (aka_settings_get_int("look", &value) == ESP_OK) {
        aka_look_set((aka_look_t)value);
    }
    if (aka_settings_get_int("motion", &value) == ESP_OK) {
        aka_look_motion_set((aka_motion_t)value);
    }
}

static void change(const aka_setting_t *setting, int32_t value)
{
    const esp_err_t err = aka_settings_set_int(setting->key, value);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "menu key=%s rc=%s", setting->key, esp_err_to_name(err));
        (void)aka_ui_toast(aka_str("settings.failed")); // a lost one is logged
    }
    aka_screen_settings_apply_looks(); // at once, also if it was not saved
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
    if ((setting->flags & AKA_SETTING_SECRET) || aka_settings_get_int(target, &value) != ESP_OK) {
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

static aka_look_row_t setting_row(int index, void *ctx)
{
    static char value[VALUE_BYTES];
    (void)ctx;
    aka_screen_settings_value(rows[index]->target, value, sizeof(value));
    return (aka_look_row_t){.label = aka_str(rows[index]->label), .value = value};
}

static void draw(void)
{
    aka_look_rows(&(aka_look_list_t){
        .count = list.count,
        .selected = aka_list_selected(list),
        .row = setting_row,
        .values = true,
        .editing = editing,
    });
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

// UI task only.
static aka_konami_t konami;
static aka_list_t about_list;

static aka_look_row_t about_row(int index, void *ctx)
{
    (void)ctx;
    switch (index) {
    case 0: return (aka_look_row_t){.label = aka_str("about.name")};
    case 1:
        return (aka_look_row_t){.label = aka_str("about.firmware"),
                                .value = aka_screen_settings_port_version()};
    default:
        return (aka_look_row_t){.label = aka_str("about.idf"),
                                .value = aka_screen_settings_port_idf()};
    }
}

static void draw_about(void)
{
    aka_look_rows(&(aka_look_list_t){
        .count = ABOUT_ROWS,
        .selected = aka_list_selected(about_list),
        .row = about_row,
        .values = true,
    });
}

static void about_enter(void)
{
    konami = (aka_konami_t){0};
    about_list = aka_list_init(labels, ABOUT_ROWS, 1, AKA_LCD_FONT_6X8);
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
    const int steps = aka_list_steps(key);
    about_list = aka_list_scroll(about_list, steps);
    return steps != 0; // MX4 still goes back
}

static const aka_screen_ops_t ABOUT_OPS = {
    .on_enter = about_enter,
    .on_event = about_event,
    .draw = draw_about,
};

AKA_SCREEN(settings_about, ABOUT_OPS);
