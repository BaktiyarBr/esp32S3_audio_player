// Toasts and popups.
#include <string.h>

#include "fake_ui.h"
#include "unity.h"

static int popup_ends;
static bool popup_selected;
static void *popup_ctx;
static int screen_keys;

static void done(bool selected, void *ctx)
{
    popup_ends++;
    popup_selected = selected;
    popup_ctx = ctx;
}

static bool on_event(const aka_event_key_t *key)
{
    (void)key;
    screen_keys++;
    return true;
}

static void draw(void) {}

static const aka_screen_ops_t OPS = {.on_event = on_event, .draw = draw};
AKA_SCREEN(blank, OPS);

void setUp(void)
{
    popup_ends = 0;
    popup_ctx = NULL;
    screen_keys = 0;
    fake_ui_start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("blank"));
    fake_ui_pump();
}

void tearDown(void) {}

static int pixels(void)
{
    return fake_ui_pixels(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT);
}

static void toast(const char *text)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_toast(text));
    fake_ui_pump();
}

static void popup(const char *text, void *ctx)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_popup(text, done, ctx));
    fake_ui_pump();
}

// Whether `text` stands at (x, y) on the display.
static bool reads(int x, int y, const char *text)
{
    aka_lcd_fb_t wanted;
    aka_lcd_fb_t shown;
    aka_fb_clear(&wanted);
    aka_fb_text(&wanted, x, y, AKA_LCD_FONT_6X8, text);
    aka_lcd_snapshot(&shown);
    for (int row = y; row < y + 8; row++) {
        for (int column = x; column < x + 6 * (int)strlen(text); column++) {
            if (aka_fb_get(&wanted, column, row) != aka_fb_get(&shown, column, row)) {
                return false;
            }
        }
    }
    return true;
}

static void test_toast_is_shown_for_2_seconds(void)
{
    toast("Hello");
    TEST_ASSERT_TRUE(reads((84 - 30) / 2, 20, "Hello"));

    fake_ui_advance(1999);
    TEST_ASSERT_TRUE(reads((84 - 30) / 2, 20, "Hello"));
    fake_ui_advance(1);

    TEST_ASSERT_EQUAL(0, pixels());
}

static void test_a_new_toast_replaces_the_old_and_starts_again(void)
{
    toast("one");
    fake_ui_advance(1500);
    toast("two");
    fake_ui_advance(1500);

    TEST_ASSERT_TRUE(reads((84 - 18) / 2, 20, "two"));
}

static void test_long_text_wraps_at_spaces_into_three_lines(void)
{
    toast("first line of a rather long message that does not end here");

    // "first line of" / "a rather long" / "message that"
    TEST_ASSERT_TRUE(reads((84 - 13 * 6) / 2, 12, "first line of"));
    TEST_ASSERT_TRUE(reads((84 - 13 * 6) / 2, 20, "a rather long"));
    TEST_ASSERT_TRUE(reads((84 - 12 * 6) / 2, 28, "message that"));
}

static void test_a_word_longer_than_a_line_is_cut(void)
{
    toast("abcdefghijklmnopqrstuvwxyz");

    TEST_ASSERT_TRUE(reads((84 - 13 * 6) / 2, 16, "abcdefghijklm"));
    TEST_ASSERT_TRUE(reads((84 - 13 * 6) / 2, 24, "nopqrstuvwxyz"));
}

static void test_very_long_utf8_text_is_cut_at_a_character(void)
{
    char text[3 * AKA_UI_TEXT_BYTES + 1];
    for (int i = 0; i < AKA_UI_TEXT_BYTES + AKA_UI_TEXT_BYTES / 2; i++) {
        memcpy(text + 2 * i, "\xD0\x96", 2);
    }
    text[3 * AKA_UI_TEXT_BYTES] = '\0';

    toast(text);

    const size_t length = strlen(fake_ui.ui.toast.text);
    TEST_ASSERT_EQUAL(AKA_UI_TEXT_BYTES - 2, length);
    TEST_ASSERT_EQUAL_STRING_LEN(text, fake_ui.ui.toast.text, length);
}

static void test_empty_toast_is_a_box_that_goes_away(void)
{
    toast("");
    TEST_ASSERT_TRUE(pixels() > 0);

    fake_ui_advance(AKA_UI_TOAST_MS);

    TEST_ASSERT_EQUAL(0, pixels());
}

static void test_popup_takes_every_key_until_select(void)
{
    int context = 0;
    popup("Delete?", &context);
    TEST_ASSERT_TRUE(reads((84 - 42) / 2, 16, "Delete?"));

    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    fake_ui_advance(10000);
    TEST_ASSERT_EQUAL(0, screen_keys);
    TEST_ASSERT_EQUAL(0, popup_ends);

    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);

    TEST_ASSERT_EQUAL(1, popup_ends);
    TEST_ASSERT_TRUE(popup_selected);
    TEST_ASSERT_EQUAL_PTR(&context, popup_ctx);
    TEST_ASSERT_EQUAL(0, pixels());
}

static void test_popup_ends_with_back(void)
{
    popup("Delete?", NULL);

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL(0, popup_ends);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL(1, popup_ends);
    TEST_ASSERT_FALSE(popup_selected);
    TEST_ASSERT_EQUAL_STRING("blank", fake_ui.ui.stack[fake_ui.ui.depth - 1]->name);
}

static void test_a_second_popup_cancels_the_first(void)
{
    popup("one", NULL);
    popup_selected = true;
    popup("two", NULL);

    TEST_ASSERT_EQUAL(1, popup_ends);
    TEST_ASSERT_FALSE(popup_selected);
}

static void test_popup_without_a_callback_just_closes(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_popup("Note", NULL, NULL));
    fake_ui_pump();

    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);

    TEST_ASSERT_EQUAL(0, pixels());
}

static void test_missing_text_is_refused(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_ui_toast(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_ui_popup(NULL, done, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_toast_is_shown_for_2_seconds);
    RUN_TEST(test_a_new_toast_replaces_the_old_and_starts_again);
    RUN_TEST(test_long_text_wraps_at_spaces_into_three_lines);
    RUN_TEST(test_a_word_longer_than_a_line_is_cut);
    RUN_TEST(test_very_long_utf8_text_is_cut_at_a_character);
    RUN_TEST(test_empty_toast_is_a_box_that_goes_away);
    RUN_TEST(test_popup_takes_every_key_until_select);
    RUN_TEST(test_popup_ends_with_back);
    RUN_TEST(test_a_second_popup_cancels_the_first);
    RUN_TEST(test_popup_without_a_callback_just_closes);
    RUN_TEST(test_missing_text_is_refused);
    return UNITY_END();
}
