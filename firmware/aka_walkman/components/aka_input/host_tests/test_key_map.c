// The default key map.
#include "fake_port.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void expect(aka_key_id_t key, const char *name, aka_action_t press, aka_action_t rotate,
                   bool scroll_repeat)
{
    TEST_ASSERT_EQUAL_STRING(name, AKA_KEY_MAP[key].name);
    TEST_ASSERT_EQUAL_INT(press, AKA_KEY_MAP[key].press);
    TEST_ASSERT_EQUAL_INT(rotate, AKA_KEY_MAP[key].rotate);
    TEST_ASSERT_EQUAL(scroll_repeat, AKA_KEY_MAP[key].scroll_repeat);
}

static void test_default_map(void)
{
    TEST_ASSERT_EQUAL_INT(6, AKA_KEY_COUNT);
    expect(AKA_KEY_MX1, "mx1", AKA_ACTION_PLAY_PAUSE, AKA_ACTION_NONE, false);
    expect(AKA_KEY_MX2, "mx2", AKA_ACTION_PREVIOUS, AKA_ACTION_NONE, true);
    expect(AKA_KEY_MX3, "mx3", AKA_ACTION_NEXT, AKA_ACTION_NONE, true);
    expect(AKA_KEY_MX4, "mx4", AKA_ACTION_MENU_BACK, AKA_ACTION_NONE, false);
    expect(AKA_KEY_SRC, "src", AKA_ACTION_SOURCE_PICKER, AKA_ACTION_NONE, false);
    expect(AKA_KEY_ENC, "enc", AKA_ACTION_SELECT, AKA_ACTION_VOLUME_SCROLL, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_default_map);
    return UNITY_END();
}
