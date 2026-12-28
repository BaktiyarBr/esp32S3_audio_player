// Which characters the fonts have, and how a cell is filled.
#include <string.h>

#include "aka_lcd_priv.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static aka_lcd_fb_t render(aka_lcd_font_t font, const char *text)
{
    aka_lcd_fb_t fb;
    aka_fb_clear(&fb);
    aka_fb_text(&fb, 0, 0, font, text);
    return fb;
}

static bool same(const aka_lcd_fb_t *a, const aka_lcd_fb_t *b)
{
    return memcmp(a->bytes, b->bytes, sizeof(a->bytes)) == 0;
}

// U+2603 is in neither font.
static aka_lcd_fb_t box(aka_lcd_font_t font)
{
    return render(font, "\xE2\x98\x83");
}

static void expect_glyphs(aka_lcd_font_t font, uint32_t first, uint32_t last)
{
    const aka_lcd_fb_t unknown = box(font);
    const aka_lcd_fb_t blank = render(font, "");
    for (uint32_t code = first; code <= last; code++) {
        char text[3] = {(char)code, '\0', '\0'};
        if (code >= 0x80) {
            text[0] = (char)(0xC0 | (code >> 6));
            text[1] = (char)(0x80 | (code & 0x3F));
        }
        const aka_lcd_fb_t fb = render(font, text);
        TEST_ASSERT_FALSE_MESSAGE(same(&fb, &unknown), text);
        TEST_ASSERT_FALSE_MESSAGE(same(&fb, &blank), text);
    }
}

static void test_both_fonts_have_every_promised_character(void)
{
    const aka_lcd_font_t fonts[] = {AKA_LCD_FONT_6X8, AKA_LCD_FONT_4X6};
    for (size_t i = 0; i < 2; i++) {
        expect_glyphs(fonts[i], 0x21, 0x7E);
        expect_glyphs(fonts[i], 0xC0, 0xFF);
        expect_glyphs(fonts[i], 0x410, 0x44F);
        expect_glyphs(fonts[i], 0x401, 0x401);
        expect_glyphs(fonts[i], 0x451, 0x451);
    }
}

static void test_unknown_and_broken_input_is_a_box(void)
{
    const aka_lcd_fb_t unknown = box(AKA_LCD_FONT_6X8);
    // A control character, a lone continuation byte, a cut sequence, an
    // overlong slash and a byte that UTF-8 never uses.
    const char *inputs[] = {"\x01", "\x80", "\xD0", "\xC0\xAF", "\xFF"};
    TEST_ASSERT_TRUE(aka_fb_get(&unknown, 0, 1));
    for (size_t i = 0; i < 3; i++) {
        const aka_lcd_fb_t fb = render(AKA_LCD_FONT_6X8, inputs[i]);
        TEST_ASSERT_TRUE_MESSAGE(same(&fb, &unknown), "not a box");
    }
    // Two bad bytes are two boxes.
    const aka_lcd_fb_t overlong = render(AKA_LCD_FONT_6X8, inputs[3]);
    const aka_lcd_fb_t two = render(AKA_LCD_FONT_6X8, "\x01\x01");
    TEST_ASSERT_TRUE(same(&overlong, &two));
    const aka_lcd_fb_t never = render(AKA_LCD_FONT_6X8, inputs[4]);
    TEST_ASSERT_TRUE(same(&never, &unknown));
}

static void test_text_after_a_cut_sequence_survives(void)
{
    const aka_lcd_fb_t cut = render(AKA_LCD_FONT_6X8, "\xD0"
                                                      "A");
    const aka_lcd_fb_t expected = render(AKA_LCD_FONT_6X8, "\x01"
                                                           "A");

    TEST_ASSERT_TRUE(same(&cut, &expected));
}

static void test_a_character_replaces_its_whole_cell_and_no_more(void)
{
    aka_lcd_fb_t fb;
    aka_fb_clear(&fb);
    aka_fb_rect(&fb, 0, 0, 20, 20, AKA_LCD_FILLED, true);

    aka_fb_text(&fb, 6, 8, AKA_LCD_FONT_6X8, " ");

    for (int y = 0; y < 20; y++) {
        for (int x = 0; x < 20; x++) {
            const bool in_cell = x >= 6 && x < 12 && y >= 8 && y < 16;
            TEST_ASSERT_EQUAL(!in_cell, aka_fb_get(&fb, x, y));
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_both_fonts_have_every_promised_character);
    RUN_TEST(test_unknown_and_broken_input_is_a_box);
    RUN_TEST(test_text_after_a_cut_sequence_survives);
    RUN_TEST(test_a_character_replaces_its_whole_cell_and_no_more);
    return UNITY_END();
}
