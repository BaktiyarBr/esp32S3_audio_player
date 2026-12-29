// The stretch type and the shapes of the screen looks, after design/lcd/lcd.js
// and fonts.js. Plain C, tested on the host.
#include <math.h>
#include <stdlib.h>

#include "aka_lcd_priv.h"
#include "aka_lcd_type.h"
#include "aka_lcd_type_priv.h"

#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))
#define COMBINING_FIRST 0x300u
#define COMBINING_LAST 0x36Fu
#define DEFAULT_THICKNESS 4
#define WIDE_BOX 30         // a narrower box keeps the letters 1 pixel apart
#define ROOMY_HEIGHT 14     // a letter this high makes room for its mark
#define TALL_MIDDLE 11      // a taller thin letter gets a double middle bar
#define SPAN_MAX 1000       // of any coordinate or size that is walked through

// The clip area, guarded by the framebuffer's lock. Empty: the whole screen.
static aka_area_t clip_area = {0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT};

// ---------------- pixels, with the lock held ----------------

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

static int larger(int a, int b)
{
    return a > b ? a : b;
}

static int bounded(int value)
{
    return larger(-SPAN_MAX, smaller(value, SPAN_MAX));
}

static void put(aka_lcd_fb_t *fb, int x, int y, aka_ink_t ink)
{
    if (x < clip_area.x || y < clip_area.y || x >= clip_area.x + clip_area.width
        || y >= clip_area.y + clip_area.height) {
        return;
    }
    const bool on = ink == AKA_INK_FLIP ? !aka_fb_get(fb, x, y) : ink == AKA_INK_DARK;
    aka_fb_pixel(fb, x, y, on);
}

// Every pixel of a rectangle takes the ink.
static const uint8_t SOLID[4] = {0xFF, 0xFF, 0xFF, 0xFF};

// The pixels of a rectangle that `pattern` picks, a byte of 8 rows for each of
// 4 columns. Whole bytes of the framebuffer at a time: the screens are drawn at
// a low CPU clock.
static void paint(aka_lcd_fb_t *fb, int x, int y, int width, int height, const uint8_t pattern[4],
                  aka_ink_t ink)
{
    x = bounded(x);
    y = bounded(y);
    const int left = larger(larger(x, clip_area.x), 0);
    const int top = larger(larger(y, clip_area.y), 0);
    const int right = smaller(smaller(x + bounded(width), clip_area.x + clip_area.width),
                              AKA_LCD_WIDTH);
    const int bottom = smaller(smaller(y + bounded(height), clip_area.y + clip_area.height),
                               AKA_LCD_HEIGHT);
    if (left >= right || top >= bottom) {
        return;
    }
    for (int bank = top / 8; bank * 8 < bottom; bank++) {
        const int first = larger(top - bank * 8, 0);
        const int past = smaller(bottom - bank * 8, 8);
        const unsigned rows = ((1u << past) - 1u) & ~((1u << first) - 1u);
        uint8_t *bytes = &fb->bytes[bank * AKA_LCD_WIDTH];
        for (int column = left; column < right; column++) {
            const uint8_t mask = (uint8_t)(rows & pattern[column & 3]);
            if (ink == AKA_INK_DARK) {
                bytes[column] |= mask;
            } else if (ink == AKA_INK_CLEAR) {
                bytes[column] &= (uint8_t)~mask;
            } else {
                bytes[column] ^= mask;
            }
        }
    }
}

static void fill(aka_lcd_fb_t *fb, int x, int y, int width, int height, aka_ink_t ink)
{
    paint(fb, x, y, width, height, SOLID, ink);
}

// Changes the pixels of column x that `rows` picks, inside the clip area.
static void ink_column(aka_lcd_fb_t *fb, int x, aka_rows_t rows, aka_ink_t ink)
{
    if (x < clip_area.x || x >= clip_area.x + clip_area.width) {
        return;
    }
    rows &= aka_fb_rows(clip_area.y, clip_area.height);
    aka_fb_column(fb, x, ink == AKA_INK_FLIP ? 0 : rows, ink == AKA_INK_CLEAR ? 0 : rows);
}

// ---------------- clip and shapes ----------------

aka_area_t aka_type_clip(aka_area_t area)
{
    (void)aka_lcd_frame_lock();
    const aka_area_t before = clip_area;
    clip_area = (aka_area_t){bounded(area.x), bounded(area.y), bounded(area.width),
                             bounded(area.height)};
    aka_lcd_frame_unlock();
    return before;
}

void aka_type_no_clip(void)
{
    (void)aka_type_clip((aka_area_t){0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT});
}

void aka_type_rect(int x, int y, int width, int height, aka_ink_t ink)
{
    aka_lcd_fb_t *fb = aka_lcd_frame_lock();
    fill(fb, x, y, width, height, ink);
    aka_lcd_frame_unlock();
}

void aka_type_box(int x, int y, int width, int height, aka_ink_t ink)
{
    x = bounded(x);
    y = bounded(y);
    width = bounded(width);
    height = bounded(height);
    aka_lcd_fb_t *fb = aka_lcd_frame_lock();
    fill(fb, x + 1, y, width - 2, height, ink);
    fill(fb, x, y + 1, 1, height - 2, ink);
    fill(fb, x + width - 1, y + 1, 1, height - 2, ink);
    aka_lcd_frame_unlock();
}

void aka_type_shade(int x, int y, int width, int height, int level, aka_ink_t ink)
{
    // The 4 x 4 ordered dither.
    static const uint8_t BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    uint8_t pattern[4] = {0};
    for (int column = 0; column < 4; column++) {
        for (int row = 0; row < 8; row++) {
            if (BAYER[(row & 3) * 4 + column] < level) {
                pattern[column] |= (uint8_t)(1u << row);
            }
        }
    }
    aka_lcd_fb_t *fb = aka_lcd_frame_lock();
    paint(fb, x, y, width, height, pattern, ink);
    aka_lcd_frame_unlock();
}

// Halves round up, as in the mock-up.
static int nearest(float value)
{
    return bounded((int)floorf(value + 0.5f));
}

void aka_type_line(float x0, float y0, float x1, float y1, aka_ink_t ink)
{
    const float longer = fmaxf(fabsf(x1 - x0), fabsf(y1 - y0));
    const int steps = longer > 1.0f ? (int)fminf(ceilf(longer), SPAN_MAX) : 1;
    aka_lcd_fb_t *fb = aka_lcd_frame_lock();
    for (int i = 0; i <= steps; i++) {
        put(fb, nearest(x0 + (x1 - x0) * i / steps), nearest(y0 + (y1 - y0) * i / steps), ink);
    }
    aka_lcd_frame_unlock();
}

void aka_type_disc(float cx, float cy, float radius, aka_ink_t ink)
{
    aka_lcd_fb_t *fb = aka_lcd_frame_lock();
    const int bottom = smaller(nearest(cy + radius + 1), AKA_LCD_HEIGHT);
    const int right = smaller(nearest(cx + radius + 1), AKA_LCD_WIDTH);
    const int top = larger(nearest(cy - radius - 1), 0);
    for (int x = larger(nearest(cx - radius - 1), 0); x <= right; x++) {
        aka_rows_t rows = 0;
        for (int y = top; y <= bottom; y++) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius) {
                rows |= aka_fb_rows(y, 1);
            }
        }
        ink_column(fb, x, rows, ink);
    }
    aka_lcd_frame_unlock();
}

// ---------------- characters to glyphs ----------------

typedef struct {
    const uint8_t *at;
    aka_type_part_t parts[AKA_TYPE_PARTS]; // of the character being handed out
    int count;
    int used;
} reader_t;

static int compare_char(const void *codepoint, const void *entry)
{
    const uint32_t wanted = *(const uint32_t *)codepoint;
    const uint32_t found = ((const aka_type_char_t *)entry)->codepoint;
    return wanted < found ? -1 : (wanted > found ? 1 : 0);
}

static uint8_t combining(const aka_type_combining_t *table, uint32_t codepoint)
{
    while (table->codepoint != 0 && table->codepoint != codepoint) {
        table++;
    }
    return table->mark;
}

static bool is_combining(uint32_t codepoint)
{
    return codepoint >= COMBINING_FIRST && codepoint <= COMBINING_LAST;
}

static void look_up(reader_t *reader, uint32_t codepoint)
{
    const aka_type_char_t *found = bsearch(&codepoint, aka_type_chars, aka_type_char_count,
                                           sizeof(aka_type_chars[0]), compare_char);
    reader->used = 0;
    reader->count = found != NULL ? found->count : 1;
    reader->parts[0] = (aka_type_part_t){.glyph = aka_type_box_glyph};
    for (int i = 0; found != NULL && i < found->count; i++) {
        reader->parts[i] = found->parts[i];
    }
}

// Puts the marks that follow as characters of their own onto `part`; with NULL
// they are dropped, as there is nothing to put them on.
static void take_marks(reader_t *reader, aka_type_part_t *part)
{
    while (*reader->at != '\0') {
        const uint8_t *next = reader->at;
        const uint32_t codepoint = aka_lcd_next_codepoint(&next);
        if (!is_combining(codepoint)) {
            return;
        }
        reader->at = next;
        const uint8_t above = combining(aka_type_combining_above, codepoint);
        const uint8_t below = combining(aka_type_combining_below, codepoint);
        if (part != NULL && above != 0) {
            part->up = above;
        }
        if (part != NULL && below != 0) {
            part->down = below;
        }
    }
}

static reader_t reader_of(const char *text)
{
    reader_t reader = {.at = (const uint8_t *)(text != NULL ? text : "")};
    take_marks(&reader, NULL);
    return reader;
}

static bool next_part(reader_t *reader, aka_type_part_t *part)
{
    if (reader->used >= reader->count) {
        if (*reader->at == '\0') {
            return false;
        }
        look_up(reader, aka_lcd_next_codepoint(&reader->at));
    }
    *part = reader->parts[reader->used++];
    if (reader->used >= reader->count) {
        take_marks(reader, part);
    }
    return true;
}

static int width_of(const char *text, const aka_type_glyph_t *face)
{
    reader_t reader = reader_of(text);
    aka_type_part_t part;
    int width = 0;
    while (next_part(&reader, &part)) {
        width += face[part.glyph].width + 1;
    }
    return width > 0 ? width - 1 : 0;
}

int aka_type_mini_width(const char *text)
{
    return width_of(text, aka_type_mini_glyphs);
}

int aka_type_bold_width(const char *text)
{
    return width_of(text, aka_type_bold_glyphs);
}

static bool lit(const aka_type_glyph_t *glyph, int column, int row)
{
    return (glyph->rows[row] >> (glyph->width - 1 - column)) & 1u;
}

// A glyph with each of its pixels `scale` wide and high.
static void draw_glyph(aka_lcd_fb_t *fb, const aka_type_glyph_t *glyph, int rows, int x, int y,
                       int scale, aka_ink_t ink)
{
    for (int column = 0; column < glyph->width; column++) {
        aka_rows_t pixels = 0;
        for (int row = 0; row < rows; row++) {
            if (lit(glyph, column, row)) {
                pixels |= aka_fb_rows(y + row * scale, scale);
            }
        }
        for (int i = 0; i < scale; i++) {
            ink_column(fb, x + column * scale + i, pixels, ink);
        }
    }
}

// ---------------- mini type ----------------

#define MARK_ROWS AKA_TYPE_MARK_HEIGHT

// Half of the room that is left, rounded down also when there is none.
static int centred(int room)
{
    return room >= 0 ? room / 2 : -((1 - room) / 2);
}

void aka_type_mini(const char *text, int x, int y, aka_ink_t ink)
{
    reader_t reader = reader_of(text);
    aka_type_part_t part;
    x = bounded(x);
    y = bounded(y);
    aka_lcd_fb_t *fb = aka_lcd_frame_lock();
    // Nothing right of the screen can show.
    while (x < AKA_LCD_WIDTH && next_part(&reader, &part)) {
        const aka_type_glyph_t *glyph = &aka_type_mini_glyphs[part.glyph];
        draw_glyph(fb, glyph, AKA_TYPE_MINI_HEIGHT, x, y, 1, ink);
        if (part.up != 0) {
            const aka_type_glyph_t *mark = &aka_type_marks_above[part.up];
            draw_glyph(fb, mark, MARK_ROWS, x + centred(glyph->width - mark->width), y - MARK_ROWS,
                       1, ink);
        }
        if (part.down != 0) {
            const aka_type_glyph_t *mark = &aka_type_marks_below[part.down];
            draw_glyph(fb, mark, MARK_ROWS, x + centred(glyph->width - mark->width),
                       y + AKA_TYPE_MINI_HEIGHT, 1, ink);
        }
        x += glyph->width + 1;
    }
    aka_lcd_frame_unlock();
}

// ---------------- stretch type ----------------

// What the text is made of, to choose how heavy it can be.
typedef struct {
    int letters;
    int fixed;    // columns that are repeated with the stroke weight
    int slots;    // columns that may also take up the room that is left
} measure_t;

static int repeating(uint8_t glyph)
{
    return __builtin_popcount(aka_type_stretch_columns[glyph]);
}

static measure_t measure(const char *text)
{
    reader_t reader = reader_of(text);
    aka_type_part_t part;
    measure_t size = {0};
    while (next_part(&reader, &part)) {
        const int slots = repeating(part.glyph);
        size.letters++;
        size.fixed += aka_type_bold_glyphs[part.glyph].width - slots;
        size.slots += slots;
    }
    return size;
}

static int needed(measure_t size, int weight, int gap)
{
    return size.fixed * weight + size.slots + (size.letters - 1) * gap;
}

typedef struct {
    int weight; // how often a column is repeated
    int gap;
    int extra;  // columns to share out over the slots
    int slots;
    int used;   // slots given out so far
} fit_t;

static fit_t fit_to(measure_t size, int width, int height, int max)
{
    int weight = max;
    while (weight > 1
           && (needed(size, weight, smaller(weight, 2)) > width
               || height < AKA_TYPE_BOLD_HEIGHT * weight)) {
        weight--;
    }
    const bool wide = needed(size, weight, smaller(weight, 2)) <= width && width > WIDE_BOX;
    const int gap = wide ? smaller(weight, 2) : 1;
    return (fit_t){.weight = weight,
                   .gap = gap,
                   .extra = larger(0, width - needed(size, weight, gap)),
                   .slots = size.slots};
}

// How high each of the 7 rows of a letter `height` pixels high is.
static void row_heights(int height, int weight, int rows[AKA_TYPE_ROWS])
{
    const int stroke = larger(1, smaller(weight, height / AKA_TYPE_BOLD_HEIGHT));
    const int middle = stroke == 1 && height > TALL_MIDDLE ? 2 : stroke;
    const int left = larger(0, height - 4 * stroke - middle);
    const int upper = (left + 1) / 2;
    const int heights[AKA_TYPE_ROWS] = {stroke,       stroke, upper, middle,
                                        left - upper, stroke, stroke};
    for (int i = 0; i < AKA_TYPE_ROWS; i++) {
        rows[i] = heights[i];
    }
}

// One letter at (x, y); returns its width.
static int stretch_letter(aka_lcd_fb_t *fb, uint8_t index, fit_t *fit,
                          const int rows[AKA_TYPE_ROWS], int x, int y, aka_ink_t ink)
{
    const aka_type_glyph_t *glyph = &aka_type_bold_glyphs[index];
    int at = x;
    for (int column = 0; column < glyph->width; column++) {
        int wide = fit->weight;
        if ((aka_type_stretch_columns[index] >> column) & 1u) {
            wide = 1 + fit->extra * (fit->used + 1) / fit->slots
                   - fit->extra * fit->used / fit->slots;
            fit->used++;
        }
        aka_rows_t pixels = 0;
        int top = y;
        for (int row = 0; row < AKA_TYPE_ROWS; top += rows[row], row++) {
            if (lit(glyph, column, row)) {
                pixels |= aka_fb_rows(top, rows[row]);
            }
        }
        for (int i = 0; i < wide; i++) {
            ink_column(fb, at + i, pixels, ink);
        }
        at += wide;
    }
    return at - x;
}

// The mark of a letter `width` wide, `scale` times its size.
static void stretch_mark(aka_lcd_fb_t *fb, const aka_type_glyph_t *mark, int x, int width, int y,
                         int scale, aka_ink_t ink)
{
    draw_glyph(fb, mark, MARK_ROWS, x + centred(width - mark->width * scale), y, scale, ink);
}

static float grown(const aka_stretch_t *how, int index, int count)
{
    return how->grow != NULL ? how->grow(index, count, how->ctx) : 1.0f;
}

void aka_type_stretch(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                      const aka_stretch_t *how)
{
    static const aka_stretch_t PLAIN = {0};
    how = how != NULL ? how : &PLAIN;
    x = bounded(x);
    y = bounded(y);
    width = bounded(width);
    height = bounded(height);
    const measure_t size = measure(text);
    fit_t fit = fit_to(size, width, height, how->max > 0 ? how->max : DEFAULT_THICKNESS);

    reader_t reader = reader_of(text);
    aka_type_part_t part;
    for (int n = 0; x < AKA_LCD_WIDTH && next_part(&reader, &part); n++) {
        // Asked for without the lock: a caller's function may draw.
        const float grow = grown(how, n, size.letters);
        int high = larger(AKA_TYPE_BOLD_HEIGHT, bounded(nearest(height * grow)));
        const int top = nearest((float)y + (how->top ? 0 : height - high));
        const bool roomy = part.up != 0 && high >= ROOMY_HEIGHT;
        const int scale = roomy && fit.weight > 1 ? 2 : 1;
        int letter = top;
        if (roomy) {
            high -= MARK_ROWS * (fit.weight > 1 ? 2 : 1) + 1;
            letter += MARK_ROWS * scale + 1;
        }
        int rows[AKA_TYPE_ROWS];
        row_heights(high, fit.weight, rows);

        aka_lcd_fb_t *fb = aka_lcd_frame_lock();
        const int wide = stretch_letter(fb, part.glyph, &fit, rows, x, letter, ink);
        if (part.up != 0) {
            stretch_mark(fb, &aka_type_marks_above[part.up], x, wide,
                         letter - MARK_ROWS * scale - 1, scale, ink);
        }
        if (part.down != 0) {
            // Below the rows as they are, which a small letter may not fill.
            stretch_mark(fb, &aka_type_marks_below[part.down], x, wide, letter + high, scale, ink);
        }
        aka_lcd_frame_unlock();
        x += wide + fit.gap;
    }
}

void aka_type_bold(const char *text, int x, int y, aka_ink_t ink)
{
    static const aka_stretch_t THIN = {.max = 1};
    aka_type_stretch(text, x, y, 0, AKA_TYPE_BOLD_HEIGHT, ink, &THIN);
}
