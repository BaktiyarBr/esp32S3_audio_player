// The screen "alarm": the three alarms and the time zone; a push on an alarm
// opens its rows. Plain C, tested on the host.
//
//   knob: turn  choose a row, or change the value    MX2 / MX3  the same
//         push  open the row, then keep the value
//   MX4         back; a changed alarm is saved on the way
#include <stdio.h>
#include <string.h>

#include "aka_screen_alarm_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 41 // behind the sleep timer
#define ROW(n) (AKA_UI_ROW_PIXELS * (n))
#define ROW_BYTES 15  // 14 characters of 6 x 8
#define LIST_ROWS 4   // the alarms and the zone
#define EDIT_ROWS 5
#define NEW_HOUR 7
#define NEW_VOLUME 30
#define SCHOOL_DAYS 0x3Eu // monday to friday
#define WEEKEND 0x41u

static const char *TAG = "alarm";

typedef enum {
    FIELD_ON,
    FIELD_HOUR,
    FIELD_MINUTE,
    FIELD_DAYS,
    FIELD_SOURCE,
    FIELD_VOLUME,
    FIELD_COUNT
} field_t;

static const struct {
    const char *name;
    const char *zone; // POSIX
} ZONES[] = {
    {"UTC", "UTC0"},
    {"London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"C.Europe", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"E.Europe", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Moscow", "MSK-3"},
    {"India", "IST-5:30"},
    {"China", "CST-8"},
    {"Japan", "JST-9"},
    {"Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Brazil", "<-03>3"},
    {"US East", "EST5EDT,M3.2.0,M11.1.0"},
    {"US Cent", "CST6CDT,M3.2.0,M11.1.0"},
    {"US Mount", "MST7MDT,M3.2.0,M11.1.0"},
    {"US Pac", "PST8PDT,M3.2.0,M11.1.0"},
};
#define ZONE_COUNT ((int)(sizeof(ZONES) / sizeof(ZONES[0])))

// What the screen holds while it is shown; too large for the UI task's stack.
typedef struct {
    aka_clock_alarm_t alarms[AKA_CLOCK_ALARMS];
    aka_clock_alarm_t draft; // the alarm that is open
    aka_screen_source_t sources[AKA_SCREEN_ALARM_SOURCES_MAX];
    size_t source_count;
    char rows[FIELD_COUNT][ROW_BYTES];
    const char *items[FIELD_COUNT];
    char zone[AKA_SCREEN_ALARM_ZONE_MAX];
} view_t;

// The UI task's.
static view_t *view;
static aka_list_t list;   // the alarms and the zone
static aka_list_t fields; // of the open alarm
static int open_slot = -1;
static bool editing; // the knob changes the value
static bool changed;

// ---------------- text ----------------

static void days_text(uint8_t days, char *out, size_t size)
{
    static const char *const NAMES[] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};
    const char *text = days == AKA_CLOCK_ALL_DAYS ? "daily"
                       : days == SCHOOL_DAYS      ? "mo-fr"
                       : days == WEEKEND          ? "sa-su"
                                                  : "mixed";
    for (int day = 0; day < 7; day++) {
        text = days == (1u << day) ? NAMES[day] : text;
    }
    snprintf(out, size, "%s", text);
}

// "last", "r:Station", "Morning" for Morning.m3u8, "Music/" for a folder.
static void source_text(const char *source, char *out, size_t size)
{
    if (strncmp(source, "radio:", 6) == 0) {
        snprintf(out, size, "r:%.*s", (int)size - 3, source + 6);
        return;
    }
    const char *slash = strrchr(source, '/');
    const char *name = slash != NULL ? slash + 1 : source;
    const char *dot = strrchr(name, '.');
    if (dot != NULL && (strcmp(dot, ".m3u8") == 0 || strcmp(dot, ".m3u") == 0)) {
        snprintf(out, size, "%.*s", (int)(dot - name), name);
    } else {
        snprintf(out, size, "%s%s", name, dot == NULL && slash != NULL ? "/" : "");
    }
}

static int zone_index(void)
{
    for (int i = 0; i < ZONE_COUNT; i++) {
        if (strcmp(ZONES[i].zone, view->zone) == 0) {
            return i;
        }
    }
    return -1;
}

static void list_rows(void)
{
    for (int i = 0; i < AKA_CLOCK_ALARMS; i++) {
        const aka_clock_alarm_t *alarm = &view->alarms[i];
        char days[6] = "off";
        if (alarm->used && alarm->on) {
            days_text(alarm->days, days, sizeof(days));
        }
        if (alarm->used) {
            snprintf(view->rows[i], ROW_BYTES, "%c %02u:%02u %.5s", (char)('1' + i),
                     alarm->hour % 24u, alarm->minute % 60u, days);
        } else {
            snprintf(view->rows[i], ROW_BYTES, "%c --:--", (char)('1' + i));
        }
    }
    const int zone = zone_index();
    snprintf(view->rows[AKA_CLOCK_ALARMS], ROW_BYTES, "Zone%c%s", editing ? '>' : ' ',
             zone >= 0 ? ZONES[zone].name : "custom");
}

static void field_row(field_t field, const char *label, const char *value)
{
    const bool marked = editing && aka_list_selected(fields) == (int)field;
    snprintf(view->rows[field], ROW_BYTES, "%-4s%c%.9s", label, marked ? '>' : ' ', value);
}

static void field_rows(void)
{
    const aka_clock_alarm_t *draft = &view->draft;
    char text[16];
    field_row(FIELD_ON, "On", draft->on ? "yes" : "no");
    snprintf(text, sizeof(text), "%02u", (unsigned)draft->hour);
    field_row(FIELD_HOUR, "Hour", text);
    snprintf(text, sizeof(text), "%02u", (unsigned)draft->minute);
    field_row(FIELD_MINUTE, "Min", text);
    days_text(draft->days, text, sizeof(text));
    field_row(FIELD_DAYS, "Days", text);
    source_text(draft->source, text, sizeof(text));
    field_row(FIELD_SOURCE, "From", text);
    snprintf(text, sizeof(text), "%u", (unsigned)draft->volume);
    field_row(FIELD_VOLUME, "Vol", text);
}

// ---------------- the alarms ----------------

static void load(void)
{
    for (size_t i = 0; i < AKA_CLOCK_ALARMS; i++) {
        if (aka_clock_alarm_get(i, &view->alarms[i]) != ESP_OK) {
            view->alarms[i] = (aka_clock_alarm_t){0};
        }
    }
    aka_screen_alarm_port_zone(view->zone, sizeof(view->zone));
}

static void open_alarm(int slot)
{
    open_slot = slot;
    editing = false;
    changed = false;
    view->draft = view->alarms[slot];
    if (!view->draft.used) {
        view->draft = (aka_clock_alarm_t){.used = true,
                                          .on = true,
                                          .hour = NEW_HOUR,
                                          .days = AKA_CLOCK_ALL_DAYS,
                                          .volume = NEW_VOLUME,
                                          .source = "last"};
    }
    view->source_count = aka_screen_alarm_port_sources(view->sources, AKA_SCREEN_ALARM_SOURCES_MAX);
    fields = aka_list_init(view->items, FIELD_COUNT, EDIT_ROWS, AKA_LCD_FONT_6X8);
}

static void save(void)
{
    const esp_err_t err = aka_clock_alarm_set((size_t)open_slot, &view->draft);
    if (err == ESP_ERR_INVALID_STATE) {
        (void)aka_ui_toast("Time not set, try again");
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "save rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Not saved");
    } else if (view->draft.on && aka_screen_alarm_port_auto_off_min() > 0) {
        (void)aka_ui_toast("Auto-off may end it!");
    } else {
        (void)aka_ui_toast("Alarm saved");
    }
}

static void close_alarm(void)
{
    if (changed) {
        save();
    }
    open_slot = -1;
    editing = false;
    load();
}

// ---------------- changing a value ----------------

static int wrapped(int value, int steps, int count)
{
    return ((value + steps) % count + count) % count;
}

// Daily, the working days, the weekend and each day; other days stay until the
// knob is turned.
static uint8_t next_days(uint8_t days, int steps)
{
    static const uint8_t CHOICES[] = {
        AKA_CLOCK_ALL_DAYS, SCHOOL_DAYS, WEEKEND, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x01};
    const int count = (int)sizeof(CHOICES);
    int at = 0;
    for (int i = 0; i < count; i++) {
        at = CHOICES[i] == days ? i : at;
    }
    return CHOICES[wrapped(at, steps > 0 ? 1 : -1, count)];
}

static void next_source(int steps)
{
    const int count = (int)view->source_count;
    if (count == 0) {
        return;
    }
    int at = -1;
    for (int i = 0; i < count; i++) {
        at = strcmp(view->sources[i], view->draft.source) == 0 ? i : at;
    }
    at = at < 0 ? 0 : wrapped(at, steps > 0 ? 1 : -1, count);
    snprintf(view->draft.source, sizeof(view->draft.source), "%s", view->sources[at]);
}

static void change_field(int steps)
{
    aka_clock_alarm_t *draft = &view->draft;
    switch ((field_t)aka_list_selected(fields)) {
    case FIELD_ON: draft->on = !draft->on; break;
    case FIELD_HOUR: draft->hour = (uint8_t)wrapped(draft->hour, steps, 24); break;
    case FIELD_MINUTE: draft->minute = (uint8_t)wrapped(draft->minute, steps, 60); break;
    case FIELD_DAYS: draft->days = next_days(draft->days, steps); break;
    case FIELD_SOURCE: next_source(steps); break;
    case FIELD_VOLUME: {
        const int volume = draft->volume + steps;
        draft->volume = (uint8_t)(volume < 1 ? 1 : volume > 100 ? 100 : volume);
        break;
    }
    case FIELD_COUNT: return;
    }
    changed = true;
}

static void change_zone(int steps)
{
    const int at = zone_index();
    const int next = at < 0 ? 0 : wrapped(at, steps > 0 ? 1 : -1, ZONE_COUNT);
    if (aka_screen_alarm_port_set_zone(ZONES[next].zone) != ESP_OK) {
        (void)aka_ui_toast("Not saved");
        return;
    }
    aka_screen_alarm_port_zone(view->zone, sizeof(view->zone));
}

// ---------------- the screen ----------------

static void on_enter(void)
{
    open_slot = -1;
    editing = false;
    view = aka_screen_alarm_port_alloc(sizeof(*view));
    if (view == NULL) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    *view = (view_t){0};
    for (int i = 0; i < FIELD_COUNT; i++) {
        view->items[i] = view->rows[i];
    }
    list = aka_list_init(view->items, AKA_CLOCK_ALARMS + 1, LIST_ROWS, AKA_LCD_FONT_6X8);
    load();
}

static void on_leave(void)
{
    if (view != NULL && open_slot >= 0 && changed) {
        save(); // left some other way than by MX4
    }
    open_slot = -1;
    aka_screen_alarm_port_free(view);
    view = NULL;
}

// MX4 closes an open alarm; the UI takes it from the first page.
static bool on_back(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_MX4 || key->action != AKA_KEY_RELEASE) {
        return false;
    }
    if (open_slot >= 0) {
        close_alarm();
        return true;
    }
    return false;
}

static bool on_event(const aka_event_key_t *key)
{
    if (view == NULL) {
        return false;
    }
    if (on_back(key)) {
        return true;
    }
    // The way to stop a snoozed alarm once its own screen has been left.
    if (open_slot < 0 && key->key == AKA_KEY_ENC && key->action == AKA_KEY_LONG
        && aka_clock_status().ring == AKA_CLOCK_RING_SNOOZED) {
        aka_clock_stop();
        (void)aka_ui_toast("Alarm stopped");
        return true;
    }
    const int steps = aka_list_steps(key);
    const bool push = key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH;
    if (steps != 0 && editing) {
        if (open_slot >= 0) {
            change_field(steps);
        } else {
            change_zone(steps);
        }
    } else if (steps != 0) {
        aka_list_t *moved = open_slot >= 0 ? &fields : &list;
        *moved = aka_list_scroll(*moved, steps);
    } else if (push && open_slot >= 0) {
        editing = !editing;
    } else if (push && aka_list_selected(list) < AKA_CLOCK_ALARMS) {
        open_alarm(aka_list_selected(list));
    } else if (push) {
        editing = !editing;
    } else {
        return false;
    }
    aka_ui_redraw();
    return true;
}

// What stands at the right of the header: why an alarm may not ring.
static const char *warning(void)
{
    const aka_clock_status_t status = aka_clock_status();
    if (status.ring == AKA_CLOCK_RING_SNOOZED) {
        return "snooze";
    }
    if (status.syncing) {
        return "sync";
    }
    if (!status.time_set) {
        return "no time";
    }
    return aka_screen_alarm_port_auto_off_min() > 0 ? "auto-off" : NULL;
}

static void draw(void)
{
    if (view == NULL) {
        aka_ui_header(0, "ALARM", NULL);
        return;
    }
    if (open_slot >= 0) {
        char title[ROW_BYTES];
        snprintf(title, sizeof(title), "ALARM %c", (char)('1' + open_slot));
        aka_ui_header(0, title, NULL);
        field_rows();
        aka_list_draw(fields, ROW(1));
        return;
    }
    aka_ui_header(0, "ALARM", warning());
    list_rows();
    aka_list_draw(list, ROW(1));
    const bool snoozed = aka_clock_status().ring == AKA_CLOCK_RING_SNOOZED;
    aka_lcd_text(0, ROW(5), AKA_LCD_FONT_6X8, snoozed ? "hold knob:stop" : "needs power on");
}

static const aka_screen_ops_t ALARM_OPS = {
    .on_enter = on_enter, .on_leave = on_leave, .on_event = on_event, .draw = draw};

AKA_SCREEN(alarm, ALARM_OPS);
AKA_MENU_ITEM("Alarm", alarm, MENU_ORDER);
