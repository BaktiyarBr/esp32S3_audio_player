// The screens of spoken mode: "spoken", the files with how far each was
// listened to, and "chapters" of the one that plays. Plain C, tested on the
// host.
//
// Both: a long push of the knob sets the next speed.
// chapters: the knob picks, a push goes there; MX2/MX3 short is back 15 s and
// forward 30 s, long the previous and next chapter.
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
#include "aka_spoken.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define CHAPTER_BYTES (AKA_SPOKEN_NAME_BYTES + 16) // with its start time before it
#define MENU_ORDER 15
#define MS_PER_S 1000

static const char *TAG = "spoken";

// The list values hold the selection only; the kit draws the rows.
static const char *const NO_ITEMS[] = {""};

// Only the UI task uses these.
static aka_list_t files;
static aka_list_t chapters;
static int shown_chapter = -1; // the one the selection last followed
static bool mx2_long;
static bool mx3_long;
static bool speed_due; // to be said, once a spoken file is there

static void report(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s rc=%s", what, esp_err_to_name(err));
        (void)aka_ui_toast(what);
    }
}

static void next_speed(void)
{
    const float speed = aka_spoken_next_speed();
    char text[24];
    const esp_err_t err = aka_spoken_set_speed(speed);
    if (err == ESP_ERR_NOT_SUPPORTED) {
        snprintf(text, sizeof(text), "Speed unavailable");
    } else {
        snprintf(text, sizeof(text), "Speed %gx", (double)aka_spoken_speed());
    }
    (void)aka_ui_toast(text);
}

// The list again, for `count` entries, where it was.
static aka_list_t sized(aka_list_t list, size_t count)
{
    if (list.count == (int)count && list.rows == 1) {
        return list;
    }
    const aka_list_t fresh = aka_list_init(NO_ITEMS, (int)count, 1, AKA_LCD_FONT_6X8);
    return aka_list_scroll(fresh, list.selected);
}

static void show_speed(void)
{
    char text[24];
    snprintf(text, sizeof(text), "Speed %gx", (double)aka_spoken_speed());
    (void)aka_ui_toast(text);
}

// ---------------- the files ----------------

// The name, and how far it was listened to: "###---", or "new".
static aka_look_row_t file_row(int index, void *ctx)
{
    static aka_spoken_item_t item; // a whole path: not on the stack
    static char value[AKA_SPOKEN_CELLS + 3];
    (void)ctx;
    if (!aka_spoken_item((size_t)index, &item)) {
        return (aka_look_row_t){.label = ""};
    }
    aka_spoken_bar(&item, value, sizeof(value));
    const size_t length = strlen(value);
    if (length >= 2 && value[0] == '[') { // the type has no brackets
        value[length - 1] = '\0';
        return (aka_look_row_t){.label = item.name, .value = value + 1};
    }
    return (aka_look_row_t){.label = item.name, .value = value};
}

static void files_draw(void)
{
    files = sized(files, aka_spoken_items());
    if (files.count == 0) {
        aka_look_notice(AKA_LOOK_ICON_SPOKEN, "Spoken",
                        aka_spoken_scanning() ? "Reading..." : "No spoken files");
        return;
    }
    aka_look_rows(
        &(aka_look_list_t){.count = files.count, .selected = files.selected, .row = file_row});
}

static void files_enter(void)
{
    aka_spoken_on_change(aka_ui_redraw);
    aka_spoken_scan();
}

static bool files_event(const aka_event_key_t *key)
{
    files = sized(files, aka_spoken_items());
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        files = aka_list_scroll(files, steps);
        return true;
    }
    if (key->key != AKA_KEY_ENC) {
        return false;
    }
    if (key->action == AKA_KEY_LONG) {
        next_speed();
        return true;
    }
    if (key->action != AKA_KEY_PUSH || files.count == 0) {
        return false;
    }
    const esp_err_t err = aka_spoken_play((size_t)files.selected);
    report("Cannot play", err);
    if (err == ESP_OK) {
        (void)aka_ui_push("chapters");
    }
    return true;
}

// ---------------- the chapters ----------------

// The start time and title; "NOW" at the one that plays.
static aka_look_row_t chapter_row(int index, void *ctx)
{
    static char label[CHAPTER_BYTES];
    const int *now = ctx;
    aka_spoken_chapter_t chapter;
    if (!aka_spoken_chapter_get((size_t)index, &chapter)) {
        return (aka_look_row_t){.label = ""};
    }
    const unsigned s = chapter.start_ms / MS_PER_S;
    snprintf(label, sizeof(label), "%u:%02u %s", s / 60, s % 60, chapter.title);
    return (aka_look_row_t){.label = label, .value = index == *now ? "NOW" : ""};
}

static void chapters_draw(void)
{
    if (!aka_spoken_active()) {
        aka_look_notice(AKA_LOOK_ICON_SPOKEN, "Chapters", "No spoken file is playing");
        return;
    }
    if (speed_due) {
        speed_due = false;
        show_speed();
    }
    chapters = sized(chapters, aka_spoken_chapters());
    int now = aka_spoken_chapter_now();
    if (now != shown_chapter && now >= 0) { // the selection follows the playing
        chapters = aka_list_scroll(chapters, now - chapters.selected);
    }
    shown_chapter = now;
    if (chapters.count == 0) {
        aka_look_notice(AKA_LOOK_ICON_SPOKEN, "Chapters", "No chapters. Prev -15s  Next +30s");
        return;
    }
    aka_look_rows(&(aka_look_list_t){
        .count = chapters.count, .selected = chapters.selected, .row = chapter_row, .ctx = &now});
}

static void chapters_enter(void)
{
    aka_spoken_on_change(aka_ui_redraw);
    shown_chapter = -1;
    mx2_long = false;
    mx3_long = false;
    speed_due = true;
}

// A short press skips on its release, a long one steps once.
static bool step_key(const aka_event_key_t *key, bool *longed, int skip_s, int step)
{
    if (key->action == AKA_KEY_PRESS) {
        *longed = false;
    } else if (key->action == AKA_KEY_LONG) {
        *longed = true;
        report("Cannot skip", aka_spoken_chapter_step(step));
    } else if (key->action == AKA_KEY_RELEASE && !*longed) {
        report("Cannot skip", aka_spoken_skip(skip_s));
    }
    return true;
}

static bool chapters_event(const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_MX2) {
        return step_key(key, &mx2_long, -AKA_SPOKEN_SKIP_BACK_S, -1);
    }
    if (key->key == AKA_KEY_MX3) {
        return step_key(key, &mx3_long, AKA_SPOKEN_SKIP_FORWARD_S, 1);
    }
    if (key->key != AKA_KEY_ENC) {
        return false;
    }
    chapters = sized(chapters, aka_spoken_chapters());
    if (key->action == AKA_KEY_ROTATE) {
        chapters = aka_list_scroll(chapters, key->value);
        return true;
    }
    if (key->action == AKA_KEY_LONG) {
        next_speed();
        return true;
    }
    if (key->action != AKA_KEY_PUSH || chapters.count == 0) {
        return false;
    }
    report("Cannot skip", aka_spoken_chapter_go((size_t)chapters.selected));
    return true;
}

static const aka_screen_ops_t FILES_OPS = {
    .on_enter = files_enter,
    .on_event = files_event,
    .draw = files_draw,
};

static const aka_screen_ops_t CHAPTERS_OPS = {
    .on_enter = chapters_enter,
    .on_event = chapters_event,
    .draw = chapters_draw,
};

AKA_SCREEN(spoken, FILES_OPS);
AKA_SCREEN(chapters, CHAPTERS_OPS);

AKA_MENU_ITEM("Spoken", spoken, MENU_ORDER);
