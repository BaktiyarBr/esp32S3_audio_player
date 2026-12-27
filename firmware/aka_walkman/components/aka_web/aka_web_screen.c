// Settings > "Web password": the player makes one and shows it. The first
// password can only come from here, never over the network. Plain C.
#include <string.h>

#include "aka_lcd.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"
#include "esp_random.h"

#define TAG "web"
#define ROW_ORDER 47 // below "Forget nets"
#define KEY "web_password"
#define LENGTH 10
#define SET_BYTES 64 // a password set from a browser
#define ROWS 3

AKA_SETTING_ITEM(web_password_screen, "Web password", ROW_ORDER);

enum { ITEM_BACK, ITEM_NEW, ITEM_REMOVE, ITEM_COUNT };

static const char *const ITEMS[ITEM_COUNT] = {"Back", "New", "Remove"};

// The UI task's.
static aka_list_t list;
static char made[LENGTH + 1]; // shown until the screen is left
static bool is_set;

static void look(void)
{
    char password[SET_BYTES];
    is_set = aka_settings_get_str(KEY, password, sizeof(password)) != ESP_OK
             || password[0] != '\0';
    memset(password, 0, sizeof(password));
}

static void enter(void)
{
    made[0] = '\0';
    look();
    list = aka_list_init(ITEMS, ITEM_COUNT, ROWS, AKA_LCD_FONT_6X8);
    // With none yet, one push makes one; with one, one push changes nothing.
    if (!is_set) {
        list = aka_list_scroll(list, ITEM_NEW);
    }
}

static void leave(void)
{
    memset(made, 0, sizeof(made));
}

// No letters that look like digits, so that it can be typed from the display.
static void make(void)
{
    static const char ALPHABET[] = "abcdefghjkmnpqrstuvwxyz23456789";
    const uint32_t count = sizeof(ALPHABET) - 1;
    const uint32_t fair = UINT32_MAX - UINT32_MAX % count;
    for (int i = 0; i < LENGTH; i++) {
        uint32_t number;
        do {
            number = esp_random();
        } while (number >= fair);
        made[i] = ALPHABET[number % count];
    }
    made[LENGTH] = '\0';
}

static void store(const char *password)
{
    const esp_err_t err = aka_settings_set_str(KEY, password);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "password not stored rc=%s", esp_err_to_name(err));
        made[0] = '\0';
        (void)aka_ui_toast("Not saved");
    }
    look();
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
    } else if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        switch (aka_list_selected(list)) {
        case ITEM_NEW:
            make();
            store(made);
            list = aka_list_scroll(list, -ITEM_COUNT); // to "Back"
            break;
        case ITEM_REMOVE:
            made[0] = '\0';
            store("");
            list = aka_list_scroll(list, -ITEM_COUNT);
            break;
        default:
            (void)aka_ui_pop();
            break;
        }
    } else {
        return false;
    }
    aka_ui_redraw();
    return true;
}

static void draw(void)
{
    aka_ui_header(0, "WEB PASSWORD", NULL);
    if (made[0] != '\0') {
        aka_lcd_text(0, 8, AKA_LCD_FONT_4X6, "Write it down:");
        aka_lcd_text(0, 15, AKA_LCD_FONT_6X8, made);
    } else {
        aka_lcd_text(0, 9, AKA_LCD_FONT_6X8, is_set ? "Set" : "None:");
        aka_lcd_text(0, 17, AKA_LCD_FONT_4X6, is_set ? "Needed to change" : "Web is read only");
    }
    aka_list_draw(list, 24);
}

static const aka_screen_ops_t OPS = {
    .on_enter = enter,
    .on_leave = leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(web_password_screen, OPS);
