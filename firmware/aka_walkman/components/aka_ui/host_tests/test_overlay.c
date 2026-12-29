// Toasts and popups.
#include <string.h>

#include "aka_look_priv.h"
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

static bool refuses_toasts;

static void draw(void)
{
    if (refuses_toasts) {
        aka_ui_no_toast();
    }
}

static const aka_screen_ops_t OPS = {.on_event = on_event, .draw = draw};
AKA_SCREEN(blank, OPS);

void setUp(void)
{
    popup_ends = 0;
    popup_ctx = NULL;
    screen_keys = 0;
    refuses_toasts = false;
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

// Whether the screen shows what `draw` alone gives. It is drawn over: the UI
// draws its own picture again when something changes.
static bool shows(const aka_lcd_fb_t *shown)
{
    aka_lcd_fb_t wanted;
    aka_lcd_snapshot(&wanted);
    return memcmp(wanted.bytes, shown->bytes, sizeof(wanted.bytes)) == 0;
}

static bool shows_toast(const char *text)
{
    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    aka_lcd_clear();
    aka_look_toast(text);
    return shows(&shown);
}

static bool shows_question(const char *title, const char *detail)
{
    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    aka_look_confirm(title, detail);
    return shows(&shown);
}

static void test_toast_is_shown_for_2_seconds(void)
{
    toast("Hello");
    TEST_ASSERT_TRUE(shows_toast("Hello"));

    fake_ui_advance(1999);
    TEST_ASSERT_TRUE(pixels() > 0);
    fake_ui_advance(1);

    TEST_ASSERT_EQUAL(0, pixels());
}

static void test_a_new_toast_replaces_the_old_and_starts_again(void)
{
    toast("one");
    fake_ui_advance(1500);
    toast("two");
    fake_ui_advance(1500);

    TEST_ASSERT_TRUE(shows_toast("two"));
}

static void test_a_long_toast_scrolls_to_its_end(void)
{
    const char *text = "first line of a rather long message";
    toast(text);
    aka_lcd_fb_t first;
    aka_lcd_snapshot(&first);

    fake_ui_advance(aka_look_toast_ms(text) - 1);

    aka_lcd_fb_t last;
    aka_lcd_snapshot(&last);
    TEST_ASSERT_TRUE(memcmp(first.bytes, last.bytes, sizeof(first.bytes)) != 0);
    fake_ui_advance(1);
    TEST_ASSERT_EQUAL(0, pixels());
}

static void test_a_popup_asks_with_its_text(void)
{
    popup("Delete?", NULL);

    TEST_ASSERT_TRUE(shows_question("Delete?", ""));
}

static void test_a_long_question_is_parted_between_words(void)
{
    popup("Forget all devices?", NULL);

    TEST_ASSERT_TRUE(shows_question("Forget all", "devices?"));
}

static void test_a_line_break_parts_title_and_detail(void)
{
    popup("Reset all?\nFactory reset", NULL);

    TEST_ASSERT_TRUE(shows_question("Reset all?", "Factory reset"));
}

static void test_a_word_too_long_for_the_title_is_the_title(void)
{
    popup("abcdefghijklmnopqrstuvwxyz", NULL);

    TEST_ASSERT_TRUE(shows_question("abcdefghijklmnopqrstuvwxyz", ""));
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

static void test_a_draw_that_asks_for_no_toast_is_not_covered(void)
{
    refuses_toasts = true;
    toast("Hello");
    TEST_ASSERT_EQUAL_INT(0, pixels());

    // Asked for one picture at a time: the toast is still there for the next.
    refuses_toasts = false;
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_TRUE(shows_toast("Hello"));
}

static void test_popup_takes_every_key_until_select(void)
{
    int context = 0;
    popup("Delete?", &context);
    TEST_ASSERT_TRUE(shows_question("Delete?", ""));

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
    RUN_TEST(test_a_long_toast_scrolls_to_its_end);
    RUN_TEST(test_a_popup_asks_with_its_text);
    RUN_TEST(test_a_long_question_is_parted_between_words);
    RUN_TEST(test_a_line_break_parts_title_and_detail);
    RUN_TEST(test_a_word_too_long_for_the_title_is_the_title);
    RUN_TEST(test_very_long_utf8_text_is_cut_at_a_character);
    RUN_TEST(test_empty_toast_is_a_box_that_goes_away);
    RUN_TEST(test_a_draw_that_asks_for_no_toast_is_not_covered);
    RUN_TEST(test_popup_takes_every_key_until_select);
    RUN_TEST(test_popup_ends_with_back);
    RUN_TEST(test_a_second_popup_cancels_the_first);
    RUN_TEST(test_popup_without_a_callback_just_closes);
    RUN_TEST(test_missing_text_is_refused);
    return UNITY_END();
}
