// The drawing primitives and both fonts against a golden picture, in the format
// of `lcd dump`.
#include <stdio.h>
#include <string.h>

#include "aka_lcd_priv.h"
#include "unity.h"

#define ROW_BYTES (AKA_LCD_WIDTH + 1)
#define PICTURE_BYTES (AKA_LCD_HEIGHT * ROW_BYTES)

void setUp(void) {}
void tearDown(void) {}

// An asymmetric arrow, 10 x 8: two bytes per row.
static const uint8_t ARROW[] = {
    0x08, 0x00, 0x0C, 0x00, 0xFE, 0x00, 0xFF, 0x00,
    0xFF, 0xC0, 0xFE, 0x00, 0x0C, 0x00, 0x08, 0x40,
};

static void draw_scene(aka_lcd_fb_t *fb)
{
    aka_fb_clear(fb);
    aka_fb_text(fb, 0, 0, AKA_LCD_FONT_6X8, "Ab1");
    aka_fb_text(fb, 24, 1, AKA_LCD_FONT_4X6, "Ab1");
    aka_fb_rect(fb, 2, 12, 20, 14, AKA_LCD_OUTLINE, true);
    aka_fb_rect(fb, 26, 12, 12, 9, AKA_LCD_FILLED, true);
    aka_fb_rect(fb, 29, 15, 6, 3, AKA_LCD_FILLED, false);
    aka_fb_line(fb, 42, 12, 70, 27, true);
    aka_fb_bitmap(fb, 3, 33, 10, 8, ARROW);
    aka_fb_text(fb, 20, 33, AKA_LCD_FONT_6X8, "Ab1");
    aka_fb_invert_rect(fb, 19, 32, 20, 10);
}

static void format(const aka_lcd_fb_t *fb, char picture[PICTURE_BYTES + 1])
{
    for (int y = 0; y < AKA_LCD_HEIGHT; y++) {
        aka_lcd_dump_row(fb, y, picture + y * ROW_BYTES);
        picture[y * ROW_BYTES + AKA_LCD_WIDTH] = '\n';
    }
    picture[PICTURE_BYTES] = '\0';
}

static void test_scene_equals_the_golden_file(void)
{
    static char drawn[PICTURE_BYTES + 1];
    static char golden[PICTURE_BYTES + 2];
    aka_lcd_fb_t fb;
    draw_scene(&fb);
    format(&fb, drawn);
    FILE *file = fopen(AKA_GOLDEN_FILE, "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, AKA_GOLDEN_FILE);
    size_t size = fread(golden, 1, sizeof(golden) - 1, file);
    fclose(file);
    golden[size] = '\0';

    if (strcmp(golden, drawn) != 0) {
        printf("%s", drawn);
    }
    TEST_ASSERT_EQUAL_STRING(golden, drawn);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_scene_equals_the_golden_file);
    return UNITY_END();
}
