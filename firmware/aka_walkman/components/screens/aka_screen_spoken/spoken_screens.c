// The screens of spoken mode: "spoken", the files with how far each was
// listened to, and "chapters" of the one that plays. Plain C, tested on the
// host.
//
// Both: a long push of the knob sets the next speed.
// chapters: the knob picks, a push goes there; MX2/MX3 short is back 15 s and
// forward 30 s, long the previous and next chapter.
#include <stdio.h>

#include "aka_lcd.h"
#include "aka_spoken.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define ROW_PIXELS 6 // of the 4x6 font
#define ROWS 6       // below the header
#define COLUMNS 21
#define NAME_COLUMNS 12 // beside a bar of 8
#define MENU_ORDER 15
#define MS_PER_S 1000

static const char *TAG = "spoken";

// The list widget wants items; these lists draw their rows themselves.
static const char *const NO_ITEMS[] = {""};

// Only the UI task uses these.
static aka_list_t files;
static aka_list_t chapters;
static int shown_chapter = -1; // the one the selection last followed
static bool mx2_long;
static bool mx3_long;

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
    if (list.count == (int)count && list.rows == ROWS) {
        return list;
    }
    const aka_list_t fresh = aka_list_init(NO_ITEMS, (int)count, ROWS, AKA_LCD_FONT_4X6);
    return aka_list_scroll(fresh, list.selected);
}

// Cuts to `columns` characters, not inside one.
static void clip(char *text, int columns)
{
    int shown = 0;
    for (char *at = text; *at != '\0'; at++) {
        if ((*at & 0xc0) != 0x80 && shown++ == columns) {
            *at = '\0';
            return;
        }
    }
}

// Characters, not bytes.
static int width_of(const char *text)
{
    int width = 0;
    for (; *text != '\0'; text++) {
        width += (*text & 0xc0) != 0x80;
    }
    return width;
}

static void row(int y, const char *text, bool selected)
{
    aka_lcd_text(0, y, AKA_LCD_FONT_4X6, text);
    if (selected) {
        aka_lcd_invert_rect(0, y, AKA_LCD_WIDTH, ROW_PIXELS);
    }
}

static void message(const char *first, const char *second)
{
    aka_lcd_text(0, 2 * AKA_UI_ROW_PIXELS, AKA_LCD_FONT_4X6, first);
    aka_lcd_text(0, 3 * AKA_UI_ROW_PIXELS, AKA_LCD_FONT_4X6, second);
}

// ---------------- the files ----------------

static void files_draw(void)
{
    files = sized(files, aka_spoken_items());
    char counter[24] = "";
    if (files.count > 0) {
        snprintf(counter, sizeof(counter), "%d/%d", files.selected + 1, files.count);
    }
    aka_ui_header(0, "SPOKEN", counter);
    if (files.count == 0) {
        message(aka_spoken_scanning() ? "Reading..." : "No spoken files", "");
        return;
    }
    for (int i = 0; i < ROWS && files.first + i < files.count; i++) {
        static aka_spoken_item_t item; // a whole path: not on the stack
        if (!aka_spoken_item((size_t)(files.first + i), &item)) {
            break;
        }
        char bar[AKA_SPOKEN_CELLS + 3];
        aka_spoken_bar(&item, bar, sizeof(bar));
        const int room = item.is_new ? COLUMNS - 4 : NAME_COLUMNS;
        clip(item.name, room);
        char text[AKA_SPOKEN_NAME_BYTES + COLUMNS];
        snprintf(text, sizeof(text), "%s%*s %s", item.name, room - width_of(item.name), "", bar);
        row(AKA_UI_ROW_PIXELS + i * ROW_PIXELS, text, files.first + i == files.selected);
    }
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

static void chapters_draw(void)
{
    char speed[24];
    snprintf(speed, sizeof(speed), "%gx", (double)aka_spoken_speed());
    aka_ui_header(0, "CHAPTERS", speed);
    if (!aka_spoken_active()) {
        message("No spoken file", "is playing");
        return;
    }
    chapters = sized(chapters, aka_spoken_chapters());
    const int now = aka_spoken_chapter_now();
    if (now != shown_chapter && now >= 0) { // the selection follows the playing
        chapters = aka_list_scroll(chapters, now - chapters.selected);
    }
    shown_chapter = now;
    if (chapters.count == 0) {
        message("No chapters", "MX2 -15s  MX3 +30s");
        return;
    }
    for (int i = 0; i < ROWS && chapters.first + i < chapters.count; i++) {
        const int at = chapters.first + i;
        aka_spoken_chapter_t chapter;
        if (!aka_spoken_chapter_get((size_t)at, &chapter)) {
            break;
        }
        const unsigned s = chapter.start_ms / MS_PER_S;
        char text[AKA_SPOKEN_NAME_BYTES + COLUMNS];
        snprintf(text, sizeof(text), "%c%u:%02u %s", at == now ? '>' : ' ', s / 60, s % 60,
                 chapter.title);
        clip(text, COLUMNS);
        row(AKA_UI_ROW_PIXELS + i * ROW_PIXELS, text, at == chapters.selected);
    }
}

static void chapters_enter(void)
{
    aka_spoken_on_change(aka_ui_redraw);
    shown_chapter = -1;
    mx2_long = false;
    mx3_long = false;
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
