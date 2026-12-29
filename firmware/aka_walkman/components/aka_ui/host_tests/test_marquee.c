// The marquee's timing: a 30 character text in a 14 character box.
#include "aka_ui_priv.h"
#include "unity.h"

#define TEXT_PIXELS (30 * 6)
#define BOX_PIXELS (14 * 6)
#define DISTANCE (TEXT_PIXELS - BOX_PIXELS)
#define SCROLL_END (1000 + DISTANCE * 100)
#define CYCLE (SCROLL_END + 1000)
void setUp(void) {}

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

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_offset_holds_then_advances_then_holds_and_restarts);
    RUN_TEST(test_next_change_is_when_the_offset_changes);
    RUN_TEST(test_text_that_fits_never_moves);
    return UNITY_END();
}
