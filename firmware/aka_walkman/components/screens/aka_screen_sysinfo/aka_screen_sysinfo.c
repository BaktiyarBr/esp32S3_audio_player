// The system information screen: a list of what aka_diag reads, again every
// second while it is visible. The knob scrolls, MX4 goes back.
#include "aka_diag.h"
#include "aka_look.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define MENU_ORDER 90

// Used by the UI task only. Not on its stack, which is small.
static aka_diag_sysinfo_t info;
static char rows[AKA_DIAG_SYSINFO_ROWS][AKA_DIAG_ROW_BYTES];
// The list value holds the selection only; the kit draws the rows.
static const char *const NO_ITEMS[] = {""};
static aka_list_t list;

// Runs in the diagnostics task.
static void changed(void)
{
    aka_ui_redraw();
}

static void on_enter(void)
{
    list = aka_list_init(NO_ITEMS, 0, 1, AKA_LCD_FONT_6X8);
    aka_diag_sysinfo_watch(changed);
}

static void on_leave(void)
{
    aka_diag_sysinfo_watch(NULL);
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps == 0) {
        return false;
    }
    list = aka_list_scroll(list, steps);
    aka_ui_redraw();
    return true;
}

// The rows of the last reading. The list keeps its place while they change.
static int fill_rows(void)
{
    if (!aka_diag_sysinfo_get(&info)) {
        return 0;
    }
    int count = 0;
    while (count < AKA_DIAG_SYSINFO_ROWS
           && aka_diag_sysinfo_row(&info, count, rows[count], sizeof(rows[count]))) {
        count++;
    }
    return count;
}

static aka_look_row_t info_row(int index, void *ctx)
{
    (void)ctx;
    return (aka_look_row_t){.label = rows[index]};
}

static void draw(void)
{
    const int count = fill_rows();
    if (count == 0) {
        aka_look_notice(AKA_LOOK_ICON_INFO, "System info", "Reading...");
        return;
    }
    list.count = count;
    list = aka_list_scroll(list, 0); // back into range
    aka_look_rows(
        &(aka_look_list_t){.count = count, .selected = aka_list_selected(list), .row = info_row});
}

static const aka_screen_ops_t OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(sysinfo, OPS);
AKA_MENU_ITEM("System info", sysinfo, MENU_ORDER);
