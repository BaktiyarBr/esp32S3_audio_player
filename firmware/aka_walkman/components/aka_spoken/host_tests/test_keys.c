// MX2 and MX3 while a spoken file plays: how a press and the track command it
// causes become one skip or chapter step.
#include "spk_keys.h"
#include "unity.h"

static spk_keys_t keys;
static spk_do_t done[16];
static int count;
static uint32_t now;

void setUp(void)
{
    keys = (spk_keys_t){0};
    count = 0;
    now = 1000;
}

void tearDown(void)
{
}

static void note(spk_do_t act)
{
    if (act != SPK_DO_NOTHING) {
        done[count++] = act;
    }
}

static void key(aka_key_id_t id, aka_key_action_t action)
{
    const aka_event_key_t event = {.key = id, .action = action};
    spk_do_t act;
    keys = spk_keys_event(keys, &event, now, &act);
    note(act);
}

static void command(bool next)
{
    spk_do_t act;
    keys = spk_keys_command(keys, next, now, &act);
    note(act);
}

static void expect(int n, spk_do_t first)
{
    TEST_ASSERT_EQUAL_INT(n, count);
    if (n > 0) {
        TEST_ASSERT_EQUAL_INT(first, done[0]);
    }
}

// A screen that sends the command on the press.
static void test_a_short_press_skips_once(void)
{
    key(AKA_KEY_MX3, AKA_KEY_PRESS);
    command(true);
    expect(0, SPK_DO_NOTHING);
    now += 100;
    key(AKA_KEY_MX3, AKA_KEY_RELEASE);
    expect(1, SPK_DO_FORWARD);
}

static void test_a_long_press_steps_a_chapter_once(void)
{
    key(AKA_KEY_MX2, AKA_KEY_PRESS);
    command(false);
    now += 500;
    key(AKA_KEY_MX2, AKA_KEY_REPEAT);
    command(false);
    now += 200;
    key(AKA_KEY_MX2, AKA_KEY_LONG);
    now += 150;
    key(AKA_KEY_MX2, AKA_KEY_REPEAT);
    command(false);
    key(AKA_KEY_MX2, AKA_KEY_RELEASE);
    command(false);
    expect(1, SPK_DO_CHAPTER_PREV);
}

// A screen that sends it on the release.
static void test_a_command_on_the_release(void)
{
    key(AKA_KEY_MX2, AKA_KEY_PRESS);
    now += 100;
    key(AKA_KEY_MX2, AKA_KEY_RELEASE);
    command(false);
    expect(1, SPK_DO_BACK);
    count = 0;
    key(AKA_KEY_MX3, AKA_KEY_PRESS);
    now += 800;
    key(AKA_KEY_MX3, AKA_KEY_LONG);
    key(AKA_KEY_MX3, AKA_KEY_RELEASE);
    command(true);
    expect(1, SPK_DO_CHAPTER_NEXT);
}

// A list that is scrolled with these keys sends no command: nothing happens.
static void test_keys_alone_do_nothing(void)
{
    key(AKA_KEY_MX3, AKA_KEY_PRESS);
    now += 800;
    key(AKA_KEY_MX3, AKA_KEY_LONG);
    key(AKA_KEY_MX3, AKA_KEY_RELEASE);
    key(AKA_KEY_MX2, AKA_KEY_PRESS);
    key(AKA_KEY_MX2, AKA_KEY_RELEASE);
    key(AKA_KEY_MX1, AKA_KEY_PRESS);
    expect(0, SPK_DO_NOTHING);
}

static void test_a_command_without_a_key_skips(void)
{
    command(true);
    expect(1, SPK_DO_FORWARD);
    count = 0;
    key(AKA_KEY_MX3, AKA_KEY_PRESS);
    key(AKA_KEY_MX3, AKA_KEY_RELEASE);
    now += SPK_KEYS_LATE_MS + 1;
    command(true);
    expect(1, SPK_DO_FORWARD);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_short_press_skips_once);
    RUN_TEST(test_a_long_press_steps_a_chapter_once);
    RUN_TEST(test_a_command_on_the_release);
    RUN_TEST(test_keys_alone_do_nothing);
    RUN_TEST(test_a_command_without_a_key_skips);
    return UNITY_END();
}
