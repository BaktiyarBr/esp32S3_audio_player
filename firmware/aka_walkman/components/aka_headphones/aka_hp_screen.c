// The menu item `Import profiles`: imports the folder and says how it went.
#include <stdio.h>

#include "aka_hp_task.h"
#include "aka_lcd.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define MENU_ORDER 85 // below Settings
#define FIRST_Y 12
#define SECOND_Y 22
#define THIRD_Y 34
#define LINE_BYTES 24

// Every visit imports again.
static void on_enter(void)
{
    if (!aka_hp_task_import_state().running) {
        aka_hp_task_import_start();
    }
}

static void line(int y, const char *text)
{
    aka_lcd_text(0, y, AKA_LCD_FONT_6X8, text);
}

static void draw(void)
{
    aka_ui_header(0, "PROFILES", NULL);
    const aka_hp_import_state_t state = aka_hp_task_import_state();
    if (!state.done) {
        line(FIRST_Y, "Importing...");
        return;
    }
    if (state.err != ESP_OK) {
        line(FIRST_Y, "Import failed");
        line(SECOND_Y, "See card");
        line(THIRD_Y, ".aka/profiles");
        return;
    }
    char text[LINE_BYTES];
    snprintf(text, sizeof(text), "Imported %u", (unsigned)state.result.imported);
    line(FIRST_Y, text);
    snprintf(text, sizeof(text), "Failed %u", (unsigned)state.result.failed);
    line(SECOND_Y, text);
}

static const aka_screen_ops_t OPS = {.on_enter = on_enter, .draw = draw};

AKA_SCREEN(profile_import, OPS);
AKA_MENU_ITEM("Import profiles", profile_import, MENU_ORDER);
