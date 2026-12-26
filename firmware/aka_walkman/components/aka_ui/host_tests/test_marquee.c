// The marquee, with a fake clock: a 30 character text in a 14 character box.
#include "fake_ui.h"
#include "unity.h"

#define TEXT "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123"
#define TEXT_PIXELS (30 * 6)
#define BOX_PIXELS (14 * 6)
#define DISTANCE (TEXT_PIXELS - BOX_PIXELS)
#define SCROLL_END (1000 + DISTANCE * 100)
#define CYCLE (SCROLL_END + 1000)
#define BOX_Y 16

static aka_marquee_t marquee;

static void draw(void)
{
    aka_marquee_draw(marquee, 0, BOX_Y, BOX_PIXELS, AKA_LCD_FONT_6X8, TEXT);
}

static void on_enter(void)
{
    marquee = aka_marquee_start();
}

static const aka_screen_ops_t OPS = {.on_enter = on_enter, .draw = draw};
AKA_SCREEN(marquee_test, OPS);

void setUp(void)
{
    fake_ui_start();
}

void tearDown(void) {}

static int offset_at(uint32_t elapsed_ms)
{
    return aka_marquee_at(TEXT_PIXELS, BOX_PIXELS, elapsed_ms).offset;
}

static void test_offset_holds_then_advances_then_holds_and_restarts(void)
{
    TEST_ASSERT_EQUAL(0, offset_at(0));
    TEST_ASSERT_EQUAL(0, offset_at(1000));
    TEST_ASSERT_EQUAL(0, offset_at(1099));
    TEST_ASSERT_EQUAL(1, offset_at(1100));
    TEST_ASSERT_EQUAL(1, offset_at(1199));
    TEST_ASSERT_EQUAL(2, offset_at(1200));
    TEST_ASSERT_EQUAL(DISTANCE - 1, offset_at(SCROLL_END - 1));
    TEST_ASSERT_EQUAL(DISTANCE, offset_at(SCROLL_END));
    TEST_ASSERT_EQUAL(DISTANCE, offset_at(CYCLE - 1));
    TEST_ASSERT_EQUAL(0, offset_at(CYCLE));
    TEST_ASSERT_EQUAL(0, offset_at(CYCLE + 1099));
    TEST_ASSERT_EQUAL(1, offset_at(CYCLE + 1100));
}

// Waiting exactly as long as asked misses no offset and finds no extra one.
static void test_next_change_is_when_the_offset_changes(void)
{
    uint32_t at = 0;
    int changes = 0;
    while (at < 2 * CYCLE) {
        const aka_marquee_step_t step = aka_marquee_at(TEXT_PIXELS, BOX_PIXELS, at);
        TEST_ASSERT_TRUE(step.next_ms > 0);
        TEST_ASSERT_EQUAL(step.offset, offset_at(at + step.next_ms - 1));
        at += step.next_ms;
        changes += offset_at(at) != step.offset ? 1 : 0;
    }
    TEST_ASSERT_EQUAL(2 * (DISTANCE + 1), changes);
}

static void test_text_that_fits_never_moves(void)
{
    const aka_marquee_step_t step = aka_marquee_at(BOX_PIXELS, BOX_PIXELS, 123456);

    TEST_ASSERT_EQUAL(0, step.offset);
    TEST_ASSERT_EQUAL(AKA_UI_NO_DEADLINE, step.next_ms);
}

// The display shows the box of TEXT scrolled by `offset` pixels, and nothing
// right of the box.
static void assert_shows_offset(int offset)
{
    aka_lcd_fb_t wanted;
    aka_lcd_fb_t shown;
    aka_fb_clear(&wanted);
    aka_fb_text(&wanted, -offset, BOX_Y, AKA_LCD_FONT_6X8, TEXT);
    aka_lcd_snapshot(&shown);
    for (int y = 0; y < AKA_LCD_HEIGHT; y++) {
        for (int x = 0; x < AKA_LCD_WIDTH; x++) {
            const bool want = x < BOX_PIXELS && aka_fb_get(&wanted, x, y);
            TEST_ASSERT_EQUAL(want, aka_fb_get(&shown, x, y));
        }
    }
}

static void test_screen_scrolls_1px_per_100ms_after_1s(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("marquee_test"));
    fake_ui_pump();
    assert_shows_offset(0);

    fake_ui_advance(1000);
    assert_shows_offset(0);
    fake_ui_advance(100);
    assert_shows_offset(1);
    fake_ui_advance(900);
    assert_shows_offset(10);
    fake_ui_advance(SCROLL_END - 2000);
    assert_shows_offset(DISTANCE);
    fake_ui_advance(999);
    assert_shows_offset(DISTANCE);
    fake_ui_advance(1);
    assert_shows_offset(0);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_offset_holds_then_advances_then_holds_and_restarts);
    RUN_TEST(test_next_change_is_when_the_offset_changes);
    RUN_TEST(test_text_that_fits_never_moves);
    RUN_TEST(test_screen_scrolls_1px_per_100ms_after_1s);
    return UNITY_END();
}
