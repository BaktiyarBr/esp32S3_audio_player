// The drawing that writes a byte at a time, against the same drawing done pixel
// by pixel here: every framebuffer is the same, byte for byte.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "aka_lcd_priv.h"
#include "aka_lcd_type.h"
#include "aka_lcd_type_priv.h"
#include "unity.h"

#define ROUNDS 2000
#define SEED 0x54u
#define TEXT_CHARS 9
#define TEXT_BYTES (TEXT_CHARS * 4 + 1)

void setUp(void) {}
void tearDown(void) {}

// ---------------- random input ----------------

static uint32_t state;

// xorshift: the same numbers on every host.
static int random_in(int low, int high)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return low + (int)(state % (uint32_t)(high - low + 1));
}

static int position(void)
{
    return random_in(-20, 100);
}

static const char *random_text(char out[TEXT_BYTES])
{
    static const char *const CHARS[] = {"A", "b", "Q", "W", "i", "1", "8", " ", ".",
                                        "-", "é", "Ç", "Ё", "Ш", "ы", "й", "…", "日"};
    out[0] = '\0';
    for (int left = random_in(0, TEXT_CHARS); left > 0; left--) {
        strcat(out, CHARS[random_in(0, (int)(sizeof(CHARS) / sizeof(CHARS[0])) - 1)]);
    }
    return out;
}

// ---------------- the pixel by pixel version ----------------

static aka_lcd_fb_t wanted;
static aka_area_t area; // the clip area of the looks' functions

static void dot(int x, int y, aka_ink_t ink)
{
    if (x < area.x || y < area.y || x >= area.x + area.width || y >= area.y + area.height) {
        return;
    }
    const bool on = ink == AKA_INK_FLIP ? !aka_fb_get(&wanted, x, y) : ink == AKA_INK_DARK;
    aka_fb_pixel(&wanted, x, y, on);
}

static void block(int x, int y, int width, int height, aka_ink_t ink)
{
    for (int row = y; row < y + height; row++) {
        for (int column = x; column < x + width; column++) {
            dot(column, row, ink);
        }
    }
}

static void shade(int x, int y, int width, int height, int level, aka_ink_t ink)
{
    static const int BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    for (int row = y; row < y + height; row++) {
        for (int column = x; column < x + width; column++) {
            if (row >= 0 && column >= 0 && BAYER[row % 4][column % 4] < level) {
                dot(column, row, ink);
            }
        }
    }
}

static void disc(float cx, float cy, float radius, aka_ink_t ink)
{
    for (int y = 0; y < AKA_LCD_HEIGHT; y++) {
        for (int x = 0; x < AKA_LCD_WIDTH; x++) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius) {
                dot(x, y, ink);
            }
        }
    }
}

static void glyph(const aka_type_glyph_t *what, int rows, int x, int y, int scale, aka_ink_t ink)
{
    for (int row = 0; row < rows; row++) {
        for (int column = 0; column < what->width; column++) {
            if ((what->rows[row] >> (what->width - 1 - column)) & 1u) {
                block(x + column * scale, y + row * scale, scale, scale, ink);
            }
        }
    }
}

// The glyphs of a text of the looks' faces; returns how many.
static int parts_of(const char *text, aka_type_part_t parts[TEXT_CHARS * AKA_TYPE_PARTS])
{
    const uint8_t *cursor = (const uint8_t *)text;
    int count = 0;
    while (*cursor != '\0') {
        const uint32_t codepoint = aka_lcd_next_codepoint(&cursor);
        size_t i = 0;
        while (i < aka_type_char_count && aka_type_chars[i].codepoint != codepoint) {
            i++;
        }
        if (i == aka_type_char_count) {
            parts[count++] = (aka_type_part_t){.glyph = aka_type_box_glyph};
            continue;
        }
        for (int part = 0; part < aka_type_chars[i].count; part++) {
            parts[count++] = aka_type_chars[i].parts[part];
        }
    }
    return count;
}

// Rounded down, also when negative.
static int half(int value)
{
    return (int)floorf((float)value / 2.0f);
}

static void mini(const char *text, int x, int y, aka_ink_t ink)
{
    aka_type_part_t parts[TEXT_CHARS * AKA_TYPE_PARTS];
    const int count = parts_of(text, parts);
    for (int i = 0; i < count; i++) {
        const aka_type_glyph_t *letter = &aka_type_mini_glyphs[parts[i].glyph];
        glyph(letter, AKA_TYPE_MINI_HEIGHT, x, y, 1, ink);
        if (parts[i].up != 0) {
            const aka_type_glyph_t *mark = &aka_type_marks_above[parts[i].up];
            glyph(mark, 2, x + half(letter->width - mark->width), y - 2, 1, ink);
        }
        if (parts[i].down != 0) {
            const aka_type_glyph_t *mark = &aka_type_marks_below[parts[i].down];
            glyph(mark, 2, x + half(letter->width - mark->width), y + AKA_TYPE_MINI_HEIGHT, 1, ink);
        }
        x += letter->width + 1;
    }
}

typedef struct {
    int letters;
    int fixed;
    int slots;
} sizes_t;

static int needed(sizes_t size, int weight, int gap)
{
    return size.fixed * weight + size.slots + (size.letters - 1) * gap;
}

static int least(int a, int b)
{
    return a < b ? a : b;
}

static int most(int a, int b)
{
    return a > b ? a : b;
}

// One letter of the stretch type; the slots given out so far are in `used`.
static int letter_at(const aka_type_part_t *part, int weight, int extra, int slots, int *used,
                     int x, int y, const int rows[AKA_TYPE_ROWS], aka_ink_t ink)
{
    const aka_type_glyph_t *what = &aka_type_bold_glyphs[part->glyph];
    int at = x;
    for (int column = 0; column < what->width; column++) {
        int wide = weight;
        if ((aka_type_stretch_columns[part->glyph] >> column) & 1u) {
            wide = 1 + extra * (*used + 1) / slots - extra * *used / slots;
            (*used)++;
        }
        int top = y;
        for (int row = 0; row < AKA_TYPE_ROWS; top += rows[row], row++) {
            if ((what->rows[row] >> (what->width - 1 - column)) & 1u) {
                block(at, top, wide, rows[row], ink);
            }
        }
        at += wide;
    }
    return at - x;
}

static void stretch(const char *text, int x, int y, int width, int height, int max, bool hang,
                    aka_ink_t ink)
{
    aka_type_part_t parts[TEXT_CHARS * AKA_TYPE_PARTS];
    const int count = parts_of(text, parts);
    sizes_t size = {.letters = count};
    for (int i = 0; i < count; i++) {
        const int slots = __builtin_popcount(aka_type_stretch_columns[parts[i].glyph]);
        size.fixed += aka_type_bold_glyphs[parts[i].glyph].width - slots;
        size.slots += slots;
    }
    int weight = max;
    while (weight > 1 && (needed(size, weight, least(weight, 2)) > width || height < 7 * weight)) {
        weight--;
    }
    const bool roomy_line = needed(size, weight, least(weight, 2)) <= width && width > 30;
    const int gap = roomy_line ? least(weight, 2) : 1;
    const int extra = most(0, width - needed(size, weight, gap));
    int used = 0;
    for (int i = 0; i < count; i++) {
        int high = most(7, height);
        int top = y + (hang ? 0 : height - high);
        const bool roomy = parts[i].up != 0 && high >= 14;
        const int scale = roomy && weight > 1 ? 2 : 1;
        if (roomy) {
            high -= 2 * (weight > 1 ? 2 : 1) + 1;
            top += 2 * scale + 1;
        }
        const int stroke = most(1, least(weight, high / 7));
        const int middle = stroke == 1 && high > 11 ? 2 : stroke;
        const int left = most(0, high - 4 * stroke - middle);
        const int upper = (left + 1) / 2;
        const int rows[AKA_TYPE_ROWS] = {stroke,       stroke, upper, middle,
                                         left - upper, stroke, stroke};
        const int wide = letter_at(&parts[i], weight, extra, size.slots, &used, x, top, rows, ink);
        if (parts[i].up != 0) {
            const aka_type_glyph_t *mark = &aka_type_marks_above[parts[i].up];
            glyph(mark, 2, x + half(wide - mark->width * scale), top - 2 * scale - 1, scale, ink);
        }
        if (parts[i].down != 0) {
            const aka_type_glyph_t *mark = &aka_type_marks_below[parts[i].down];
            glyph(mark, 2, x + half(wide - mark->width * scale), top + high, scale, ink);
        }
        x += wide + gap;
    }
}

// Text of the fixed fonts, whole cells, cut to [from, to). Returns the column
// after the last one it covers there.
static int cells(int x, int y, aka_lcd_font_t font, const char *text, int from, int to)
{
    const int cell_width = font == AKA_LCD_FONT_4X6 ? 4 : 6;
    const int cell_height = font == AKA_LCD_FONT_4X6 ? 6 : 8;
    const uint8_t *cursor = (const uint8_t *)text;
    int end = from;
    // A line that is wholly off the screen covers nothing.
    if (y <= -cell_height || y >= AKA_LCD_HEIGHT) {
        return from;
    }
    while (*cursor != '\0' && x < to) {
        const uint32_t codepoint = aka_lcd_next_codepoint(&cursor);
        // The order of the font tables: ASCII, Latin-1, Yo, Cyrillic, yo, box.
        size_t index = AKA_LCD_GLYPH_COUNT - 1;
        if (codepoint >= 0x20 && codepoint <= 0x7E) {
            index = codepoint - 0x20;
        } else if (codepoint >= 0xC0 && codepoint <= 0xFF) {
            index = 95 + codepoint - 0xC0;
        } else if (codepoint == 0x401) {
            index = 159;
        } else if (codepoint >= 0x410 && codepoint <= 0x44F) {
            index = 160 + codepoint - 0x410;
        }
        for (int column = 0; column < cell_width; column++) {
            unsigned bits = 0;
            if (font == AKA_LCD_FONT_6X8 && column < 5) {
                bits = aka_lcd_font6x8_columns[index][column];
            } else if (font == AKA_LCD_FONT_4X6) {
                bits = aka_lcd_font4x6_columns[index][column];
            }
            for (int row = 0; row < cell_height; row++) {
                if (x + column >= from && x + column < to) {
                    aka_fb_pixel(&wanted, x + column, y + row, (bits >> row) & 1u);
                }
            }
        }
        x += cell_width;
        end = x < from ? from : least(x, to);
    }
    return end;
}

// ---------------- both, on the same content ----------------

typedef enum {
    FILLED,
    INVERTED,
    TYPE_RECT,
    TYPE_BOX,
    SHADED,
    DISC,
    TEXT_FIXED,
    TEXT_WINDOW,
    TEXT_MINI,
    TEXT_BOLD,
    TEXT_STRETCH,
    KINDS,
} kind_t;

// One drawing of `kind`, on `drawn` or on the driver's framebuffer.
static void draw_both(kind_t kind, aka_lcd_fb_t *drawn)
{
    char buffer[TEXT_BYTES];
    const int x = position();
    const int y = position();
    const int width = random_in(-3, 90);
    const int height = random_in(-3, 55);
    const aka_ink_t ink = (aka_ink_t)random_in(AKA_INK_CLEAR, AKA_INK_FLIP);
    const bool on = ink == AKA_INK_DARK;
    const aka_lcd_font_t font = random_in(0, 1) ? AKA_LCD_FONT_6X8 : AKA_LCD_FONT_4X6;

    switch (kind) {
    case FILLED:
        aka_fb_rect(drawn, x, y, width, height, AKA_LCD_FILLED, on);
        for (int row = 0; row < AKA_LCD_HEIGHT; row++) {
            for (int column = 0; column < AKA_LCD_WIDTH; column++) {
                if (column >= x && column < x + width && row >= y && row < y + height) {
                    aka_fb_pixel(&wanted, column, row, on);
                }
            }
        }
        return;
    case INVERTED:
        aka_fb_invert_rect(drawn, x, y, width, height);
        for (int row = 0; row < AKA_LCD_HEIGHT; row++) {
            for (int column = 0; column < AKA_LCD_WIDTH; column++) {
                if (column >= x && column < x + width && row >= y && row < y + height) {
                    aka_fb_pixel(&wanted, column, row, !aka_fb_get(&wanted, column, row));
                }
            }
        }
        return;
    case TEXT_FIXED: {
        const char *text = random_text(buffer);
        aka_fb_text(drawn, x, y, font, text);
        (void)cells(x, y, font, text, 0, AKA_LCD_WIDTH);
        return;
    }
    case TEXT_WINDOW: {
        const char *text = random_text(buffer);
        const int from = random_in(0, AKA_LCD_WIDTH - 1);
        const int to = random_in(from, AKA_LCD_WIDTH);
        const int end = aka_fb_text_within(drawn, x, y, font, text, from, to);
        TEST_ASSERT_EQUAL(cells(x, y, font, text, from, to), end);
        return;
    }
    default: break;
    }
}

static void draw_on_driver(kind_t kind)
{
    char buffer[TEXT_BYTES];
    const int x = position();
    const int y = position();
    const int width = random_in(-3, 90);
    const int height = random_in(-3, 55);
    const aka_ink_t ink = (aka_ink_t)random_in(AKA_INK_CLEAR, AKA_INK_FLIP);

    switch (kind) {
    case TYPE_RECT:
        aka_type_rect(x, y, width, height, ink);
        block(x, y, width, height, ink);
        return;
    case TYPE_BOX:
        aka_type_box(x, y, width, height, ink);
        block(x + 1, y, width - 2, height, ink);
        block(x, y + 1, 1, height - 2, ink);
        block(x + width - 1, y + 1, 1, height - 2, ink);
        return;
    case SHADED: {
        const int level = random_in(0, 16);
        aka_type_shade(x, y, width, height, level, ink);
        shade(x, y, width, height, level, ink);
        return;
    }
    case DISC: {
        const float cx = (float)x + (float)random_in(0, 9) / 10.0f;
        const float radius = (float)random_in(0, 200) / 10.0f;
        aka_type_disc(cx, (float)y, radius, ink);
        disc(cx, (float)y, radius, ink);
        return;
    }
    case TEXT_MINI: {
        const char *text = random_text(buffer);
        aka_type_mini(text, x, y, ink);
        mini(text, x, y, ink);
        return;
    }
    case TEXT_BOLD: {
        const char *text = random_text(buffer);
        aka_type_bold(text, x, y, ink);
        stretch(text, x, y, 0, AKA_TYPE_BOLD_HEIGHT, 1, false, ink);
        return;
    }
    case TEXT_STRETCH: {
        const char *text = random_text(buffer);
        const aka_stretch_t how = {.max = random_in(1, 6), .top = random_in(0, 1) == 1};
        const int high = random_in(7, 45);
        aka_type_stretch(text, x, y, width, high, ink, &how);
        stretch(text, x, y, width, high, how.max, how.top, ink);
        return;
    }
    default: break;
    }
}

static bool on_driver(kind_t kind)
{
    return kind == TYPE_RECT || kind == TYPE_BOX || kind == SHADED || kind == DISC
           || kind == TEXT_MINI || kind == TEXT_BOLD || kind == TEXT_STRETCH;
}

static void test_byte_writes_equal_pixel_writes(void)
{
    static aka_lcd_fb_t drawn;
    state = SEED;
    for (int round = 0; round < ROUNDS; round++) {
        const kind_t kind = (kind_t)(round % KINDS);
        for (int i = 0; i < AKA_LCD_FB_BYTES; i++) {
            wanted.bytes[i] = (uint8_t)random_in(0, 255);
        }
        drawn = wanted;
        area = (aka_area_t){0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT};
        aka_type_no_clip();
        if (on_driver(kind)) {
            // Every other one with a clip area.
            if (random_in(0, 1) == 1) {
                area = (aka_area_t){position(), position(), random_in(-3, 90), random_in(-3, 55)};
                (void)aka_type_clip(area);
            }
            aka_lcd_fb_t *frame = aka_lcd_frame_lock();
            *frame = drawn;
            aka_lcd_frame_unlock();
            draw_on_driver(kind);
            aka_lcd_snapshot(&drawn);
        } else {
            draw_both(kind, &drawn);
        }
        char where[48];
        snprintf(where, sizeof(where), "round %d, kind %d", round, (int)kind);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(wanted.bytes, drawn.bytes, AKA_LCD_FB_BYTES, where);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_byte_writes_equal_pixel_writes);
    return UNITY_END();
}
