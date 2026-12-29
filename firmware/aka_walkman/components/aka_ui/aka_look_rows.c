// The lists and the main menu of both looks, as design/lcd/looks.js draws them,
// and their sliding and blinking. UI task only. Plain C, tested on the host.
#include <math.h>
#include <string.h>

#include "aka_look_priv.h"
#include "aka_ui_priv.h"

// Of the rest of the way, per step.
#define SLIDE_PART 0.35f
#define SLIDE_DONE 0.02f // rows
#define BLINK_MS 1200
#define BLINK_SHOWN_MS 800
#define VALUE_BOX 44       // of a value in a Cassette row
#define LOUD_VALUE_BOX 50  // of a value in a small Loud type row
#define LOUD_SMALL 8
#define LOUD_BIG 26
#define MENU_PITCH 40      // pixels between two icons of the menu

static struct {
    bool live;
    int count;
    float at; // the row the picture is at; between two while it slides
} slide;

static struct {
    bool on;
    uint32_t since_ms;
} blink;

void aka_look_rows_restart(void)
{
    slide.live = false;
    blink.on = false;
}

// Moves the picture one step towards `selected`, the short way round if the
// list goes round, and asks for the next step.
static float slide_to(int selected, int count, bool round)
{
    float to_go = (float)selected - slide.at;
    if (!slide.live || slide.count != count || !aka_ui_may_move()) {
        to_go = 0.0f;
    } else if (round) {
        to_go -= (float)count * floorf(to_go / (float)count + 0.5f);
    }
    if (fabsf(to_go) * (1.0f - SLIDE_PART) < SLIDE_DONE) {
        slide.at = (float)selected;
    } else {
        slide.at += to_go * SLIDE_PART;
        if (round) {
            slide.at -= (float)count * floorf(slide.at / (float)count);
        }
        aka_ui_redraw_in(AKA_LOOK_SLIDE_MS);
    }
    slide.live = true;
    slide.count = count;
    return slide.at;
}

// Whether the value that is being changed shows now.
static bool blink_shows(bool editing)
{
    if (!editing) {
        blink.on = false;
        return true;
    }
    const uint32_t now = aka_ui_now_ms();
    if (!blink.on) {
        blink.on = true;
        blink.since_ms = now;
    }
    const uint32_t at = (now - blink.since_ms) % BLINK_MS;
    aka_ui_redraw_in(at < BLINK_SHOWN_MS ? BLINK_SHOWN_MS - at : BLINK_MS - at);
    return at < BLINK_SHOWN_MS;
}

static int nearest(float value)
{
    return (int)floorf(value + 0.5f);
}

static float between(float value, float low, float high)
{
    return value < low ? low : (value > high ? high : value);
}

typedef struct {
    const aka_look_list_t *list;
    float at;
    bool value_shows; // of the chosen row
} view_t;

typedef struct {
    const char *label;
    const char *value;
} texts_t;

static texts_t texts_of(const view_t *view, int index)
{
    const aka_look_row_t row = view->list->row(index, view->list->ctx);
    return (texts_t){row.label != NULL ? row.label : "", row.value != NULL ? row.value : ""};
}

// Where in the list one is, at the right edge.
static int mark_top(const view_t *view)
{
    const int last = view->list->count > 1 ? view->list->count - 1 : 1;
    return nearest(view->at / (float)last * 40.0f);
}

// ---------------- Cassette: spines on a shelf ----------------

static void spine(const view_t *view, int index)
{
    const float off = (float)index - view->at;
    const float close = between(1.0f - fabsf(off), 0.0f, 1.0f);
    const int y = nearest(19.0f + off * 12.0f + between(off, -1.0f, 1.0f) * 3.0f - close * 3.0f);
    const int height = nearest(11.0f + close * 6.0f);
    const int x = nearest(9.0f - close * 9.0f);
    const texts_t texts = texts_of(view, index);
    const bool chosen = index == view->list->selected;
    int value_width = aka_type_mini_width(texts.value);
    value_width = value_width < VALUE_BOX ? value_width : VALUE_BOX;

    aka_type_box(x, y, 90, height, AKA_INK_DARK);
    if (close > 0.5f) { // pulled out
        aka_type_box(x + 2, y + 2, 78, height - 4, AKA_INK_CLEAR);
        aka_look_bold_in(texts.label, x + 4, y + 5, 73 - (value_width > 0 ? value_width + 3 : 0),
                         AKA_INK_DARK);
        if (value_width > 0 && (!chosen || view->value_shows)) {
            aka_look_mini_right(texts.value, 78, y + 6, VALUE_BOX, AKA_INK_DARK);
        }
        return;
    }
    const bool values = view->list->values;
    const aka_area_t label_area = {0, 0, values ? 76 - value_width : 80, 48};
    (void)aka_type_clip(label_area);
    aka_type_mini(texts.label, x + 4, y + 3, AKA_INK_CLEAR);
    aka_type_no_clip();
    if (values && value_width > 0) {
        aka_look_mini_right(texts.value, 79, y + 3, VALUE_BOX, AKA_INK_CLEAR);
    }
}

static void cassette_rows(const view_t *view)
{
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_shade(0, 0, 84, 48, 5, AKA_INK_DARK);
    const int first = (int)floorf(view->at) - 3;
    for (int i = first; i <= view->at + 3.0f; i++) {
        if (i >= 0 && i < view->list->count) {
            spine(view, i);
        }
    }
    aka_type_rect(81, 0, 3, 48, AKA_INK_DARK);
    aka_type_rect(82, mark_top(view), 2, 8, AKA_INK_CLEAR);
}

// ---------------- Loud type: the chosen row swells ----------------

static int row_height(const view_t *view, int index)
{
    const float close = between(1.0f - fabsf((float)index - view->at), 0.0f, 1.0f);
    return nearest(LOUD_SMALL + (LOUD_BIG - LOUD_SMALL) * close);
}

static void swollen_row(const view_t *view, int index, int top, int height)
{
    const texts_t texts = texts_of(view, index);
    aka_type_rect(0, top, 84, height, AKA_INK_DARK);
    if (view->list->values && *texts.value != '\0') {
        aka_look_mini_in(texts.label, 2, top + 3, 78, AKA_INK_CLEAR);
        if (index == view->list->selected && !view->value_shows) {
            return;
        }
        // 2.6 times its width, as far as the row goes.
        const int wanted = (aka_type_bold_width(texts.value) * 13 + 2) / 5;
        aka_look_poster_ink(texts.value, 2, top + 10, wanted < 78 ? wanted : 78, height - 12,
                            AKA_INK_CLEAR, 1);
        return;
    }
    aka_look_poster_ink(texts.label, 2, top + 2, 78, height - 4, AKA_INK_CLEAR,
                        height > 20 ? 2 : 1);
}

static void small_row(const view_t *view, int index, int top)
{
    const texts_t texts = texts_of(view, index);
    int value_width = aka_type_mini_width(texts.value);
    value_width = value_width < LOUD_VALUE_BOX ? value_width : LOUD_VALUE_BOX;
    const int room = value_width > 0 ? value_width + 3 : 0;
    (void)aka_type_clip((aka_area_t){0, 0, 80 - room, 48});
    aka_type_mini(texts.label, 2, top + 2, AKA_INK_DARK);
    aka_type_no_clip();
    if (value_width > 0 && (index != view->list->selected || view->value_shows)) {
        aka_look_mini_right(texts.value, 80, top + 2, LOUD_VALUE_BOX, AKA_INK_DARK);
    }
}

static void loud_row(const view_t *view, int index, int top)
{
    if (index < 0 || index >= view->list->count || top > 47 || top < -LOUD_BIG) {
        return;
    }
    const int height = row_height(view, index);
    if (height > (LOUD_BIG + LOUD_SMALL) / 2) {
        swollen_row(view, index, top, height);
    } else {
        small_row(view, index, top);
    }
}

static void loud_rows(const view_t *view)
{
    aka_look_fill(AKA_INK_CLEAR);
    const int base = (int)floorf(view->at);
    const int first = 10 - nearest((view->at - (float)base) * (LOUD_SMALL + 2));
    int top = first;
    for (int i = base; i < base + 5; i++) {
        loud_row(view, i, top);
        top += row_height(view, i) + 1;
    }
    top = first;
    for (int i = base - 1; i > base - 4; i--) {
        top -= LOUD_SMALL + 1;
        loud_row(view, i, top);
    }
    aka_type_rect(82, mark_top(view), 2, 8, AKA_INK_FLIP);
}

// ---------------- the lists ----------------

static int within(int selected, int count)
{
    return selected < 0 ? 0 : (selected >= count ? count - 1 : selected);
}

void aka_look_rows(const aka_look_list_t *list)
{
    if (list == NULL || list->count <= 0 || list->row == NULL) {
        const char *empty = list != NULL && list->empty != NULL ? list->empty : "Nothing here";
        aka_look_notice(AKA_LOOK_ICON_INFO, "Empty", empty);
        return;
    }
    aka_look_list_t shown = *list;
    shown.selected = within(list->selected, list->count);
    const view_t view = {
        .list = &shown,
        .at = slide_to(shown.selected, shown.count, false),
        .value_shows = blink_shows(shown.editing),
    };
    if (aka_look() == AKA_LOOK_LOUD) {
        loud_rows(&view);
    } else {
        cassette_rows(&view);
    }
}

// ---------------- the main menu ----------------

// The screens the menu knows a picture for; the others get AKA_LOOK_ICON_INFO.
static aka_look_icon_t icon_of(const char *screen)
{
    static const struct {
        const char *screen;
        aka_look_icon_t icon;
    } ICONS[] = {
        {"library", AKA_LOOK_ICON_LIBRARY},     {"queue", AKA_LOOK_ICON_QUEUE},
        {"stations", AKA_LOOK_ICON_RADIO},      {"sources", AKA_LOOK_ICON_SOURCES},
        {"bluetooth", AKA_LOOK_ICON_BLUETOOTH}, {"lyrics", AKA_LOOK_ICON_LYRICS},
        {"spectrum", AKA_LOOK_ICON_VISUALIZER}, {"alarm", AKA_LOOK_ICON_ALARM},
        {"sleeptimer", AKA_LOOK_ICON_SLEEP},    {"usbshare", AKA_LOOK_ICON_USB},
        {"settings", AKA_LOOK_ICON_SETTINGS},   {"update", AKA_LOOK_ICON_UPDATE},
        {"sysinfo", AKA_LOOK_ICON_INFO},        {"wifi", AKA_LOOK_ICON_WIFI},
        {"search", AKA_LOOK_ICON_SEARCH},       {"phone", AKA_LOOK_ICON_PHONE},
        {"spoken", AKA_LOOK_ICON_SPOKEN},       {"mpd", AKA_LOOK_ICON_MPD},
        {"dlna", AKA_LOOK_ICON_DLNA},           {"profile_import", AKA_LOOK_ICON_PROFILES},
    };
    for (size_t i = 0; i < sizeof(ICONS) / sizeof(ICONS[0]); i++) {
        if (strcmp(ICONS[i].screen, screen) == 0) {
            return ICONS[i].icon;
        }
    }
    return AKA_LOOK_ICON_INFO;
}

static aka_look_row_t menu_row(int index, void *ctx)
{
    const aka_menu_item_t *const *entries = ctx;
    return (aka_look_row_t){.label = entries[index]->title};
}

// The icons on a strip of film, the chosen one framed in the middle.
static void carousel(int count, int selected, const aka_menu_item_t *const *entries)
{
    const float at = slide_to(selected, count, true);
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_rect(0, 0, 84, 34, AKA_INK_DARK);
    const int moved = ((nearest(at * MENU_PITCH) % 8) + 8) % 8;
    for (int i = -1; i < 12; i++) {
        aka_type_rect(i * 8 - moved, 2, 4, 2, AKA_INK_CLEAR);
        aka_type_rect(i * 8 - moved, 30, 4, 2, AKA_INK_CLEAR);
    }
    for (int i = (int)floorf(at) - 2; i <= at + 2.0f; i++) {
        const int x = nearest(42.0f + ((float)i - at) * MENU_PITCH);
        const aka_look_icon_t icon = icon_of(entries[((i % count) + count) % count]->screen);
        if (fabsf((float)i - at) < 0.5f) {
            aka_type_box(x - 16, 5, 32, 24, AKA_INK_CLEAR);
            aka_look_icon(x - 10, 7, icon, AKA_INK_DARK);
        } else {
            aka_look_icon(x - 10, 7, icon, AKA_INK_CLEAR);
        }
    }
    aka_look_bold_centred(entries[selected]->title, 2, 38, 80, AKA_INK_DARK);
}

void aka_look_menu(int count, int selected, const aka_menu_item_t *const *entries)
{
    if (count <= 0) {
        aka_look_notice(AKA_LOOK_ICON_INFO, "Menu", "Nothing here");
        return;
    }
    selected = within(selected, count);
    if (aka_look() != AKA_LOOK_LOUD) {
        carousel(count, selected, entries);
        return;
    }
    // Loud type shows the menu as a list of names.
    aka_look_rows(&(aka_look_list_t){
        .count = count, .selected = selected, .row = menu_row, .ctx = (void *)entries});
}
