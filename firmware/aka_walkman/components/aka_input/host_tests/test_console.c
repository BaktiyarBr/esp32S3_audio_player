// The `input` console command.
#include "aka_console_priv.h"
#include "fake_port.h"
#include "unity.h"

void setUp(void)
{
    fake_reset();
}

void tearDown(void) {}

static void expect_inject(const char *line, aka_key_id_t key, aka_key_action_t action, int value)
{
    const int before = fake.sent_count;
    aka_console_execute(line);
    TEST_ASSERT_EQUAL_INT(before + 1, fake.sent_count);
    TEST_ASSERT_EQUAL_INT(AKA_INPUT_MSG_INJECT, fake.sent.type);
    TEST_ASSERT_EQUAL_INT(key, fake.sent.inject.key);
    TEST_ASSERT_EQUAL_INT(action, fake.sent.inject.action);
    TEST_ASSERT_EQUAL_INT(value, fake.sent.inject.value);
}

static void test_log_on_and_off(void)
{
    aka_console_execute("input log on");
    TEST_ASSERT_EQUAL_INT(AKA_INPUT_MSG_LOG, fake.sent.type);
    TEST_ASSERT_EQUAL_UINT32(1, fake.sent.value);
    aka_console_execute("input log off");
    TEST_ASSERT_EQUAL_UINT32(0, fake.sent.value);
}

static void test_inject(void)
{
    expect_inject("input inject mx1 press", AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    expect_inject("input inject mx1 release", AKA_KEY_MX1, AKA_KEY_RELEASE, 0);
    expect_inject("input inject mx4 long", AKA_KEY_MX4, AKA_KEY_LONG, 0);
    expect_inject("input inject mx2 repeat", AKA_KEY_MX2, AKA_KEY_REPEAT, 0);
    expect_inject("input inject mx3 double", AKA_KEY_MX3, AKA_KEY_DOUBLE, 0);
    expect_inject("input inject enc push", AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    expect_inject("input inject enc rot +3", AKA_KEY_ENC, AKA_KEY_ROTATE, 3);
    expect_inject("input inject enc rot -2", AKA_KEY_ENC, AKA_KEY_ROTATE, -2);
}

static void test_bad_lines_send_nothing(void)
{
    static const char *const LINES[] = {
        "input",
        "input log",
        "input log maybe",
        "input inject",
        "input inject mx1",
        "input inject mx5 press",
        "input inject src press",
        "input inject mx1 squeeze",
        "input inject mx1 rot 1",
        "input inject mx1 push",
        "input inject enc press",
        "input inject enc rot",
        "input inject enc rot 0",
        "input inject enc rot 40000",
        "input inject enc rot 3x",
        "input inject mx1 press 1",
    };
    for (size_t i = 0; i < sizeof(LINES) / sizeof(LINES[0]); i++) {
        aka_console_execute(LINES[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake.sent_count, LINES[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_log_on_and_off);
    RUN_TEST(test_inject);
    RUN_TEST(test_bad_lines_send_nothing);
    return UNITY_END();
}
