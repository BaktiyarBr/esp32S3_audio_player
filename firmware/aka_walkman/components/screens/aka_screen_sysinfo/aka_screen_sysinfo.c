// The system information screen: a list of what aka_diag reads, again every
// second while it is visible. The knob scrolls, MX4 goes back.
#include "aka_diag.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define LIST_Y AKA_UI_ROW_PIXELS
#define LIST_ROWS 6 // of 6 pixels each
#define MENU_ORDER 90

// Used by the UI task only. Not on its stack, which is small.
static aka_diag_sysinfo_t info;
static char rows[AKA_DIAG_SYSINFO_ROWS][AKA_DIAG_ROW_BYTES];
static const char *items[AKA_DIAG_SYSINFO_ROWS];
static aka_list_t list;

// Runs in the diagnostics task.
static void changed(void)
{
    aka_ui_redraw();
}

static void on_enter(void)
{
    list = aka_list_init(items, 0, LIST_ROWS, AKA_LCD_FONT_4X6);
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
        items[count] = rows[count];
        count++;
    }
    return count;
}

static void draw(void)
{
    aka_ui_header(0, "SYSINFO", NULL);
    const int count = fill_rows();
    if (count == 0) {
        aka_lcd_text(0, LIST_Y, AKA_LCD_FONT_4X6, "Reading...");
        return;
    }
    list.count = count;
    aka_list_draw(list, LIST_Y);
}

static const aka_screen_ops_t OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(sysinfo, OPS);
AKA_MENU_ITEM("System info", sysinfo, MENU_ORDER);
