// The hidden animation: its pace, its loop and the way out.
#include <string.h>

#include "fake_ui.h"
#include "unity.h"

// What EMBED_FILES does on the board.
__asm__(".section .rodata\n"
        ".global _binary_animation_1bpp_start\n"
        "_binary_animation_1bpp_start:\n"
        ".incbin \"" FRAMES_FILE "\"\n"
        ".global _binary_animation_1bpp_end\n"
        "_binary_animation_1bpp_end:\n"
        ".previous\n");

#define FRAME_MS 100
#define LOOP_MS (20 * FRAME_MS)

void setUp(void)
{
    fake_ui_start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("animation"));
    fake_ui_pump();
}

void tearDown(void) {}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void test_first_frame(void)
{
    fake_ui_assert_golden("animation_first.txt");
}

static void test_frames_change_and_loop(void)
{
    static char first[FAKE_DUMP_BYTES];
    static char now[FAKE_DUMP_BYTES];
    fake_ui_dump(first);
    fake_ui_advance(LOOP_MS / 2);
    fake_ui_dump(now);
    TEST_ASSERT_NOT_EQUAL(0, strcmp(first, now));
    fake_ui_advance(LOOP_MS / 2);
    fake_ui_dump(now);
    TEST_ASSERT_EQUAL_STRING(first, now);
}

static void test_any_key_leaves(void)
{
    static const aka_event_key_t keys[] = {
        {.key = AKA_KEY_MX1, .action = AKA_KEY_PRESS},
        {.key = AKA_KEY_SRC, .action = AKA_KEY_PRESS},
        {.key = AKA_KEY_ENC, .action = AKA_KEY_PUSH},
        {.key = AKA_KEY_ENC, .action = AKA_KEY_ROTATE, .value = -1},
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("animation"));
        fake_ui_pump();
        fake_ui_key(keys[i].key, keys[i].action, keys[i].value);
        TEST_ASSERT_EQUAL_STRING("home", top());
    }
}

static void test_back_leaves_one_screen_only(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_first_frame);
    RUN_TEST(test_frames_change_and_loop);
    RUN_TEST(test_any_key_leaves);
    RUN_TEST(test_back_leaves_one_screen_only);
    return UNITY_END();
}
