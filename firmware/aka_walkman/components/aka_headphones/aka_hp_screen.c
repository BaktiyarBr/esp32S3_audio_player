// The menu item `Import profiles`: imports the folder and says how it went.
#include <stdio.h>

#include "aka_hp_task.h"
#include "aka_look.h"
#include "aka_ui.h"

#define MENU_ORDER 85 // below Settings
#define TEXT_BYTES 48

// Every visit imports again.
static void on_enter(void)
{
    if (!aka_hp_task_import_state().running) {
        aka_hp_task_import_start();
    }
}

static void notice(const char *text)
{
    aka_look_notice(AKA_LOOK_ICON_PROFILES, "Profiles", text);
}

static void draw(void)
{
    const aka_hp_import_state_t state = aka_hp_task_import_state();
    if (!state.done) {
        notice("Importing...");
        return;
    }
    if (state.err != ESP_OK) {
        notice("Import failed. See card .aka/profiles");
        return;
    }
    char text[TEXT_BYTES];
    snprintf(text, sizeof(text), "Imported %u  Failed %u", (unsigned)state.result.imported,
             (unsigned)state.result.failed);
    notice(text);
}

static const aka_screen_ops_t OPS = {.on_enter = on_enter, .draw = draw};

AKA_SCREEN(profile_import, OPS);
AKA_MENU_ITEM("Import profiles", profile_import, MENU_ORDER);
