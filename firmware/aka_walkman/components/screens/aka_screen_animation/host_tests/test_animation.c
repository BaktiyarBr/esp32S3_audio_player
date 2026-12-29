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

// Stand in for the screen it is opened from and for the source picker.
static void blank_draw(void) {}
static const aka_screen_ops_t BLANK_OPS = {.draw = blank_draw};
AKA_SCREEN(settings_about, BLANK_OPS);
AKA_SCREEN(sources, BLANK_OPS);

static void open_from_about(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("settings_about"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("animation"));
    fake_ui_pump();
}

void setUp(void)
{
    fake_ui_start();
    open_from_about();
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
        {.key = AKA_KEY_MX3, .action = AKA_KEY_PRESS},
        {.key = AKA_KEY_ENC, .action = AKA_KEY_PUSH},
        {.key = AKA_KEY_ENC, .action = AKA_KEY_ROTATE, .value = -1},
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        open_from_about();
        fake_ui_key(keys[i].key, keys[i].action, keys[i].value);
        TEST_ASSERT_EQUAL_STRING("settings_about", top());
    }
}

// Queues a press without handling it, as the input task's events arrive.
static void queue_press(aka_key_id_t key)
{
    const aka_ui_msg_t msg = {.type = AKA_UI_MSG_KEY, .key = {.key = key, .action = AKA_KEY_PRESS}};
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_port_send(&msg));
}

static void test_two_keys_at_once_leave_one_screen(void)
{
    queue_press(AKA_KEY_MX1);
    queue_press(AKA_KEY_MX2);
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("settings_about", top());
}

// Holding MX1: the press goes to About, then the long press opens the source
// picker on top of it, and MX4 goes back to About.
static void test_holding_mx1_opens_the_source_picker_over_about(void)
{
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL_STRING("settings_about", top());

    fake_ui_key(AKA_KEY_MX1, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("sources")); // what the long press does
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("sources", top());

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL_STRING("settings_about", top());
}

static void test_back_leaves_one_screen_only(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("settings_about", top());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_first_frame);
    RUN_TEST(test_frames_change_and_loop);
    RUN_TEST(test_any_key_leaves);
    RUN_TEST(test_back_leaves_one_screen_only);
    RUN_TEST(test_two_keys_at_once_leave_one_screen);
    RUN_TEST(test_holding_mx1_opens_the_source_picker_over_about);
    return UNITY_END();
}
