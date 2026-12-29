// The 21 x 21 icons, made of shapes: design/lcd/icons.js, and in the same style
// the ones it lacks (phone, spoken, MPD, DLNA, profiles).
#include <math.h>

#include "aka_look.h"

// The ink of the icon and of its cut-outs.
typedef struct {
    aka_ink_t a;
    aka_ink_t b;
} inks_t;

typedef void (*icon_fn)(int x, int y, inks_t ink);

static void library(int x, int y, inks_t ink)
{
    static const int BOOKS[3][3] = {{0, 4, 17}, {5, 4, 21}, {10, 4, 19}}; // x, width, height
    for (int n = 0; n < 3; n++) {
        const int left = x + BOOKS[n][0];
        const int width = BOOKS[n][1];
        const int height = BOOKS[n][2];
        aka_type_rect(left, y + 21 - height, width, height, ink.a);
        aka_type_rect(left + 1, y + 24 - height, width - 2, 2, ink.b);
    }
    for (int j = 0; j < 19; j++) { // the leaning one
        aka_type_rect(x + 14 + j / 5, y + 2 + j, 4, 1, ink.a);
    }
}

static void radio(int x, int y, inks_t ink)
{
    aka_type_line(x + 3, y + 7, x + 17, y, ink.a);
    aka_type_box(x, y + 7, 21, 14, ink.a);
    aka_type_disc(x + 6, y + 14, 4, ink.b);
    aka_type_disc(x + 6, y + 14, 2, ink.a);
    aka_type_rect(x + 13, y + 10, 6, 2, ink.b);
    aka_type_rect(x + 13, y + 14, 2, 4, ink.b);
    aka_type_rect(x + 17, y + 14, 2, 4, ink.b);
}

static void bluetooth(int x, int y, inks_t ink)
{
    for (int d = 0; d <= 1; d++) {
        const int left = x + d;
        aka_type_line(left + 10, y, left + 10, y + 20, ink.a);
        aka_type_line(left + 10, y, left + 15, y + 5, ink.a);
        aka_type_line(left + 15, y + 5, left + 4, y + 15, ink.a);
        aka_type_line(left + 4, y + 5, left + 15, y + 15, ink.a);
        aka_type_line(left + 15, y + 15, left + 10, y + 20, ink.a);
    }
}

static void lyrics(int x, int y, inks_t ink)
{
    aka_type_box(x, y + 1, 21, 15, ink.a);
    aka_type_rect(x + 4, y + 15, 5, 3, ink.a);
    aka_type_rect(x + 4, y + 18, 3, 2, ink.a);
    aka_type_rect(x + 4, y + 5, 13, 2, ink.b);
    aka_type_rect(x + 4, y + 9, 8, 2, ink.b);
}

static void alarm(int x, int y, inks_t ink)
{
    aka_type_disc(x + 3, y + 4, 3, ink.a);
    aka_type_disc(x + 17, y + 4, 3, ink.a);
    aka_type_disc(x + 10, y + 11, 9.4f, ink.b);
    aka_type_disc(x + 10, y + 11, 8.6f, ink.a);
    aka_type_disc(x + 10, y + 11, 6.3f, ink.b);
    aka_type_rect(x + 10, y + 7, 2, 5, ink.a);
    aka_type_rect(x + 10, y + 11, 5, 2, ink.a);
    aka_type_rect(x + 3, y + 19, 3, 2, ink.a);
    aka_type_rect(x + 15, y + 19, 3, 2, ink.a);
}

static void settings(int x, int y, inks_t ink)
{
    static const int SLIDERS[3][2] = {{2, 5}, {9, 12}, {16, 7}}; // x, height of the knob
    for (int n = 0; n < 3; n++) {
        const int left = x + SLIDERS[n][0];
        const int knob = y + SLIDERS[n][1];
        aka_type_rect(left, y, 3, 21, ink.a);
        aka_type_rect(left - 2, knob - 1, 7, 6, ink.b);
        aka_type_box(left - 2, knob, 7, 4, ink.a);
    }
}

static void queue(int x, int y, inks_t ink)
{
    for (int i = 0; i < 4; i++) {
        aka_type_rect(x + (i > 0 ? 0 : 7), y + 2 + i * 5, i > 0 ? 21 : 14, 3, ink.a);
    }
    for (int i = 0; i < 4; i++) {
        aka_type_rect(x + i, y + i, 1, 7 - 2 * i, ink.a);
    }
}

static void sources(int x, int y, inks_t ink)
{
    aka_type_box(x + 3, y, 15, 21, ink.a);
    for (int j = 0; j < 4; j++) {
        aka_type_rect(x + 3, y + j, 4 - j, 1, ink.b);
    }
    for (int i = 0; i < 3; i++) {
        aka_type_rect(x + 8 + i * 3, y + 2, 2, 5, ink.b);
    }
    aka_type_rect(x + 6, y + 11, 9, 7, ink.b);
}

static void visualizer(int x, int y, inks_t ink)
{
    static const int BARS[5] = {7, 14, 21, 11, 17};
    for (int i = 0; i < 5; i++) {
        aka_type_rect(x + i * 4 + 1, y + 21 - BARS[i], 3, BARS[i], ink.a);
    }
}

static void sleep_timer(int x, int y, inks_t ink)
{
    aka_type_disc(x + 9, y + 11, 9.4f, ink.a);
    aka_type_disc(x + 14, y + 7, 8, ink.b);
    aka_type_rect(x + 14, y + 1, 6, 1, ink.a);
    aka_type_line(x + 19, y + 1, x + 14, y + 6, ink.a);
    aka_type_rect(x + 14, y + 6, 6, 1, ink.a);
}

static void info(int x, int y, inks_t ink)
{
    aka_type_disc(x + 10, y + 10, 10.3f, ink.a);
    aka_type_rect(x + 9, y + 4, 3, 3, ink.b);
    aka_type_rect(x + 9, y + 9, 3, 8, ink.b);
}

static void update(int x, int y, inks_t ink)
{
    aka_type_rect(x + 8, y, 5, 8, ink.a);
    for (int i = 0; i < 7; i++) {
        aka_type_rect(x + 4 + i, y + 7 + i, 13 - 2 * i, 1, ink.a);
    }
    aka_type_rect(x, y + 13, 3, 8, ink.a);
    aka_type_rect(x + 18, y + 13, 3, 8, ink.a);
    aka_type_rect(x, y + 18, 21, 3, ink.a);
}

static void usb(int x, int y, inks_t ink)
{
    aka_type_box(x + 5, y, 11, 9, ink.a);
    aka_type_rect(x + 7, y + 3, 2, 3, ink.b);
    aka_type_rect(x + 12, y + 3, 2, 3, ink.b);
    aka_type_box(x + 3, y + 8, 15, 8, ink.a);
    aka_type_rect(x + 9, y + 16, 3, 5, ink.a);
}

static void wifi(int x, int y, inks_t ink)
{
    static const float ARCS[3] = {19, 13, 7};
    for (int n = 0; n < 3; n++) {
        for (int j = 0; j < 20; j++) {
            for (int i = -10; i <= 10; i++) {
                const float away = sqrtf((float)(i * i + (19 - j) * (19 - j)));
                if (away <= ARCS[n] && away > ARCS[n] - 2.6f && (i < 0 ? -i : i) <= 20 - j) {
                    aka_type_rect(x + 10 + i, y + j, 1, 1, ink.a);
                }
            }
        }
    }
    aka_type_disc(x + 10, y + 19, 1.5f, ink.a);
}

static void search(int x, int y, inks_t ink)
{
    aka_type_disc(x + 8, y + 8, 8.3f, ink.a);
    aka_type_disc(x + 8, y + 8, 5.3f, ink.b);
    for (int i = -1; i < 3; i++) {
        aka_type_line(x + 13 + i, y + 14, x + 18 + i, y + 19, ink.a);
    }
}

static void battery(int x, int y, inks_t ink)
{
    aka_type_box(x, y + 4, 18, 13, ink.a);
    aka_type_rect(x + 18, y + 8, 3, 5, ink.a);
    aka_type_rect(x + 2, y + 6, 14, 9, ink.b);
    aka_type_rect(x + 3, y + 7, 3, 7, ink.a);
}

// A telephone: the screen and the button under it.
static void phone(int x, int y, inks_t ink)
{
    aka_type_box(x + 4, y, 13, 21, ink.a);
    aka_type_rect(x + 6, y + 3, 9, 13, ink.b);
    aka_type_rect(x + 9, y + 18, 3, 1, ink.b);
}

// An open book: spoken files.
static void spoken(int x, int y, inks_t ink)
{
    for (int page = 0; page <= 11; page += 11) {
        aka_type_box(x + page, y + 2, 10, 17, ink.a);
        for (int line = 6; line <= 14; line += 4) {
            aka_type_rect(x + page + 2, y + line, 6, 2, ink.b);
        }
    }
}

// A music server: three units in a rack.
static void mpd(int x, int y, inks_t ink)
{
    for (int unit = 0; unit < 3; unit++) {
        const int top = y + unit * 7 + 1;
        aka_type_box(x + 1, top, 19, 6, ink.a);
        aka_type_rect(x + 4, top + 2, 2, 2, ink.b);
        aka_type_rect(x + 9, top + 2, 8, 2, ink.b);
    }
}

// A screen that is played to.
static void dlna(int x, int y, inks_t ink)
{
    aka_type_box(x, y + 1, 21, 16, ink.a);
    aka_type_rect(x + 2, y + 3, 17, 12, ink.b);
    for (int i = 0; i < 5; i++) {
        aka_type_rect(x + 8 + i, y + 5 + i, 1, 9 - 2 * i, ink.a);
    }
    aka_type_rect(x + 9, y + 17, 3, 2, ink.a);
    aka_type_rect(x + 5, y + 19, 11, 2, ink.a);
}

// Headphones: whose sound the profiles are.
static void profiles(int x, int y, inks_t ink)
{
    aka_type_disc(x + 10, y + 11, 10.3f, ink.a);
    aka_type_disc(x + 10, y + 11, 7.3f, ink.b);
    aka_type_rect(x, y + 12, 21, 10, ink.b);
    aka_type_box(x, y + 10, 6, 11, ink.a);
    aka_type_box(x + 15, y + 10, 6, 11, ink.a);
}

static const icon_fn ICONS[AKA_LOOK_ICON_COUNT] = {
    [AKA_LOOK_ICON_LIBRARY] = library,
    [AKA_LOOK_ICON_RADIO] = radio,
    [AKA_LOOK_ICON_BLUETOOTH] = bluetooth,
    [AKA_LOOK_ICON_LYRICS] = lyrics,
    [AKA_LOOK_ICON_ALARM] = alarm,
    [AKA_LOOK_ICON_SETTINGS] = settings,
    [AKA_LOOK_ICON_QUEUE] = queue,
    [AKA_LOOK_ICON_SOURCES] = sources,
    [AKA_LOOK_ICON_VISUALIZER] = visualizer,
    [AKA_LOOK_ICON_SLEEP] = sleep_timer,
    [AKA_LOOK_ICON_INFO] = info,
    [AKA_LOOK_ICON_UPDATE] = update,
    [AKA_LOOK_ICON_USB] = usb,
    [AKA_LOOK_ICON_WIFI] = wifi,
    [AKA_LOOK_ICON_SEARCH] = search,
    [AKA_LOOK_ICON_BATTERY] = battery,
    [AKA_LOOK_ICON_PHONE] = phone,
    [AKA_LOOK_ICON_SPOKEN] = spoken,
    [AKA_LOOK_ICON_MPD] = mpd,
    [AKA_LOOK_ICON_DLNA] = dlna,
    [AKA_LOOK_ICON_PROFILES] = profiles,
};

void aka_look_icon(int x, int y, aka_look_icon_t icon, aka_ink_t ink)
{
    if ((unsigned)icon >= AKA_LOOK_ICON_COUNT) {
        return;
    }
    ICONS[icon](x, y, (inks_t){ink, ink == AKA_INK_DARK ? AKA_INK_CLEAR : AKA_INK_DARK});
}
