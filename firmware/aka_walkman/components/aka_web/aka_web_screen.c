// Settings > "Web password": the player makes one and shows it. The first
// password can only come from here, never over the network. Plain C.
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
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
#define TEXT_BYTES 64

AKA_SETTING_ITEM(web_password_screen, "Web password", ROW_ORDER);

enum { ITEM_BACK, ITEM_NEW, ITEM_REMOVE, ITEM_COUNT };

static const char *const ITEMS[ITEM_COUNT] = {"Back", "New", "Remove"};

// The UI task's.
static aka_list_t list;
static char made[LENGTH + 1]; // shown until the screen is left
static bool is_set;
static bool options_shown; // else what there is to know covers them

static void look(void)
{
    char password[SET_BYTES];
    is_set = aka_settings_get_str(KEY, password, sizeof(password)) != ESP_OK || password[0] != '\0';
    memset(password, 0, sizeof(password));
}

static void enter(void)
{
    made[0] = '\0';
    options_shown = false;
    look();
    list = aka_list_init(ITEMS, ITEM_COUNT, 1, AKA_LCD_FONT_6X8);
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
        options_shown = true;
        list = aka_list_scroll(list, steps);
    } else if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        switch (aka_list_selected(list)) {
        case ITEM_NEW:
            options_shown = false; // to show what was made
            make();
            store(made);
            list = aka_list_scroll(list, -ITEM_COUNT); // to "Back"
            break;
        case ITEM_REMOVE:
            options_shown = false;
            made[0] = '\0';
            store("");
            list = aka_list_scroll(list, -ITEM_COUNT);
            break;
        default: (void)aka_ui_pop(); break;
        }
    } else {
        return false;
    }
    aka_ui_redraw();
    return true;
}

// The new password, or whether there is one, above the choices.
static aka_look_row_t password_row(int index, void *ctx)
{
    (void)ctx;
    if (index > 0) {
        return (aka_look_row_t){.label = ITEMS[index - 1]};
    }
    const char *state = is_set ? "Password set" : "No password";
    return (aka_look_row_t){.label = made[0] != '\0' ? made : state};
}

// With what a push does, as the choices are not seen. The type writes capitals,
// and the password is in small letters.
static void draw_state(void)
{
    if (made[0] != '\0') {
        // It stands still to be copied: the large title of Loud type holds it
        // whole, in Cassette the line below does.
        static const char HINT[] = "Write it down: web password, small letters. Push: back";
        const bool loud = aka_look() == AKA_LOOK_LOUD;
        aka_look_notice(AKA_LOOK_ICON_SETTINGS, loud ? made : HINT, loud ? HINT : made);
        return;
    }
    char text[TEXT_BYTES];
    snprintf(text, sizeof(text), "%s - Push: %s - Turn: more",
             is_set ? "Web password needed to change" : "Web is read only",
             aka_list_selected(list) == ITEM_NEW ? "make one" : "back");
    aka_look_notice(AKA_LOOK_ICON_SETTINGS, is_set ? "Password set" : "No password", text);
}

static void draw(void)
{
    if (!options_shown) {
        draw_state();
        return;
    }
    aka_look_rows(&(aka_look_list_t){
        .count = ITEM_COUNT + 1, .selected = aka_list_selected(list) + 1, .row = password_row});
}

static const aka_screen_ops_t OPS = {
    .on_enter = enter,
    .on_leave = leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(web_password_screen, OPS);
