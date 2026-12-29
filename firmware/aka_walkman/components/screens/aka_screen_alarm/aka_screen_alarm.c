// The screen "alarm": the three alarms and the time zone; a push on an alarm
// opens its rows. Plain C, tested on the host.
//
//   knob: turn  choose a row, or change the value    MX2 / MX3  the same
//         push  open the row, then keep the value
//   MX4         back; a changed alarm is saved on the way
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
#include "aka_screen_alarm_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 41 // behind the sleep timer
#define LIST_ITEMS (AKA_CLOCK_ALARMS + 1) // the alarms and the zone
#define LABEL_BYTES 16
#define VALUE_BYTES AKA_CLOCK_SOURCE_MAX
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
    char label[LABEL_BYTES]; // of the row the kit asked for last
    char value[VALUE_BYTES];
    char zone[AKA_SCREEN_ALARM_ZONE_MAX];
} view_t;

// The list values hold the selection only; the kit draws the rows.
static const char *const NO_ITEMS[] = {""};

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

// ---------------- the rows ----------------

// What stands above the alarms: why one may not ring.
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

static aka_look_row_t shown_row(void)
{
    return (aka_look_row_t){.label = view->label, .value = view->value};
}

static void alarm_text(int slot)
{
    const aka_clock_alarm_t *alarm = &view->alarms[slot];
    if (!alarm->used) {
        snprintf(view->label, sizeof(view->label), "%c --:--", (char)('1' + slot));
        return;
    }
    snprintf(view->label, sizeof(view->label), "%c %02u:%02u", (char)('1' + slot),
             alarm->hour % 24u, alarm->minute % 60u);
    if (alarm->on) {
        days_text(alarm->days, view->value, sizeof(view->value));
    } else {
        snprintf(view->value, sizeof(view->value), "off");
    }
}

// The warning if there is one, the alarms, the zone, and what is to be known.
static aka_look_row_t list_row(int index, void *ctx)
{
    const char *above = ctx; // the warning, or NULL
    view->label[0] = '\0';
    view->value[0] = '\0';
    if (above != NULL && index-- == 0) {
        return (aka_look_row_t){.label = above};
    }
    if (index < AKA_CLOCK_ALARMS) {
        alarm_text(index);
    } else if (index == AKA_CLOCK_ALARMS) {
        const int zone = zone_index();
        snprintf(view->label, sizeof(view->label), "Zone");
        snprintf(view->value, sizeof(view->value), "%s", zone >= 0 ? ZONES[zone].name : "custom");
    } else {
        const bool snoozed = aka_clock_status().ring == AKA_CLOCK_RING_SNOOZED;
        return (aka_look_row_t){.label = snoozed ? "hold knob:stop" : "needs power on"};
    }
    return shown_row();
}

static void field_text(field_t field)
{
    const aka_clock_alarm_t *draft = &view->draft;
    static const char *const NAMES[FIELD_COUNT] = {"On", "Hour", "Min", "Days", "From", "Vol"};
    char *value = view->value;
    const size_t size = sizeof(view->value);
    snprintf(view->label, sizeof(view->label), "%s", NAMES[field]);
    switch (field) {
    case FIELD_ON: snprintf(value, size, "%s", draft->on ? "yes" : "no"); break;
    case FIELD_HOUR: snprintf(value, size, "%02u", (unsigned)draft->hour); break;
    case FIELD_MINUTE: snprintf(value, size, "%02u", (unsigned)draft->minute); break;
    case FIELD_DAYS: days_text(draft->days, value, size); break;
    case FIELD_SOURCE: source_text(draft->source, value, size); break;
    case FIELD_VOLUME: snprintf(value, size, "%u", (unsigned)draft->volume); break;
    case FIELD_COUNT: break;
    }
}

// Which alarm is open, then its values.
static aka_look_row_t field_row(int index, void *ctx)
{
    (void)ctx;
    view->value[0] = '\0';
    if (index == 0) {
        snprintf(view->label, sizeof(view->label), "Alarm %c", (char)('1' + open_slot));
    } else {
        field_text((field_t)(index - 1));
    }
    return shown_row();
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
    fields = aka_list_init(NO_ITEMS, FIELD_COUNT, 1, AKA_LCD_FONT_6X8);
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
    list = aka_list_init(NO_ITEMS, LIST_ITEMS, 1, AKA_LCD_FONT_6X8);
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

static void draw(void)
{
    if (view == NULL) {
        aka_look_notice(AKA_LOOK_ICON_ALARM, "Alarm", "No memory");
        return;
    }
    if (open_slot >= 0) {
        aka_look_rows(&(aka_look_list_t){.count = FIELD_COUNT + 1,
                                         .selected = aka_list_selected(fields) + 1,
                                         .row = field_row,
                                         .values = true,
                                         .editing = editing});
        return;
    }
    const char *above = warning();
    const int lead = above != NULL ? 1 : 0;
    aka_look_rows(&(aka_look_list_t){.count = lead + LIST_ITEMS + 1,
                                     .selected = lead + aka_list_selected(list),
                                     .row = list_row,
                                     .ctx = (void *)above,
                                     .values = true,
                                     .editing = editing});
}

static const aka_screen_ops_t ALARM_OPS = {
    .on_enter = on_enter, .on_leave = on_leave, .on_event = on_event, .draw = draw};

AKA_SCREEN(alarm, ALARM_OPS);
AKA_MENU_ITEM("Alarm", alarm, MENU_ORDER);
