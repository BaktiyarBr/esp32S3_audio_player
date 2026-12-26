// The `dac` command: what each form prints.
#include <string.h>

#include "aka_cs43131.h"
#include "fake_dac.h"
#include "test_execute/capture.h"
#include "unity.h"

void setUp(void)
{
    aka_cs43131_power_down();
    fake_reset(fake_default_setup());
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());
}

void tearDown(void)
{
    TEST_ASSERT_TRUE(fake_hv_never_set());
}

static void test_help_names_every_form(void)
{
    const char *help = aka_console_commands()->help;

    const char *const forms[] = {"dac id",  "dac vol", "dac mute", "dac gain", "dac regs",
                                 "dac fmt", "dac off", "dac on",   "dac hp",   "dac load"};
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(help, forms[i]), forms[i]);
    }
}

static void test_id_follows_the_power_state(void)
{
    TEST_ASSERT_EQUAL_STRING("cs43131: id=0x43131 rev=B1\nOK\n", run_line("dac id"));
    TEST_ASSERT_EQUAL_STRING("OK\n", run_line("dac off"));
    TEST_ASSERT_EQUAL_STRING("ERR DAC is off\n", run_line("dac id"));
    TEST_ASSERT_EQUAL_STRING("I cs43131: id=0x43131 rev=B1\nOK\n", run_line("dac on"));
    TEST_ASSERT_EQUAL_STRING("cs43131: id=0x43131 rev=B1\nOK\n", run_line("dac id"));
}

static void test_volume_mute_and_gain(void)
{
    TEST_ASSERT_EQUAL_STRING("OK\n", run_line("dac vol -20"));
    TEST_ASSERT_EQUAL_STRING("W cs43131: volume -200.0 dB clamped to -80.0 dB\nOK\n",
                             run_line("dac vol -200"));
    TEST_ASSERT_EQUAL_STRING("OK\n", run_line("dac mute 1"));
    TEST_ASSERT_EQUAL_STRING("OK\n", run_line("dac gain low"));
    TEST_ASSERT_EQUAL_STRING("ERR usage: dac vol <db>\n", run_line("dac vol loud"));
    TEST_ASSERT_EQUAL_STRING("ERR usage: dac vol <db>\n", run_line("dac vol nan"));
    TEST_ASSERT_EQUAL_STRING("ERR usage: dac mute <0|1>\n", run_line("dac mute yes"));
    TEST_ASSERT_EQUAL_STRING("ERR usage: dac gain <low|mid|high>\n", run_line("dac gain hv"));
}

static void test_regs_dumps_16_registers_with_the_mute_bits(void)
{
    run_line("dac mute 1");

    const char *output = run_line("dac regs");

    int lines = 0;
    for (const char *at = strstr(output, "reg 0x"); at != NULL; at = strstr(at + 1, "reg 0x")) {
        lines++;
    }
    TEST_ASSERT_EQUAL(16, lines);
    TEST_ASSERT_NOT_NULL(strstr(output, "reg 0x90003=0xEF\n"));
}

static void test_format_errors(void)
{
    TEST_ASSERT_EQUAL_STRING("I cs43131: format rate=44100 bits=16 clk=pll\nOK\n",
                             run_line("dac fmt 44100 16"));
    TEST_ASSERT_EQUAL_STRING("W cs43131: unsupported format rate=12345 bits=16\n"
                             "ERR unsupported format rate=12345 bits=16\n",
                             run_line("dac fmt 12345 16"));
    TEST_ASSERT_EQUAL_STRING("ERR usage: dac fmt <rate> <bits>\n", run_line("dac fmt 48k 16"));
}

static void test_hp_and_load(void)
{
    TEST_ASSERT_EQUAL_STRING("cs43131: hp present=1 reg=0x40\nOK\n", run_line("dac hp"));
    TEST_ASSERT_EQUAL_STRING("cs43131: load ohm_a=33.0 ohm_b=31.0\nOK\n", run_line("dac load"));
    run_line("dac fmt 48000 24");
    TEST_ASSERT_EQUAL_STRING("ERR DAC is off or playing (dac mute 1 first)\n",
                             run_line("dac load"));
}

static void test_unknown_forms(void)
{
    const char *usage = "ERR usage: dac id|vol|mute|gain|regs|fmt|off|on|hp|load (see help)\n";
    TEST_ASSERT_EQUAL_STRING(usage, run_line("dac"));
    TEST_ASSERT_EQUAL_STRING(usage, run_line("dac reset"));
    TEST_ASSERT_EQUAL_STRING(usage, run_line("dac vol"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_help_names_every_form);
    RUN_TEST(test_id_follows_the_power_state);
    RUN_TEST(test_volume_mute_and_gain);
    RUN_TEST(test_regs_dumps_16_registers_with_the_mute_bits);
    RUN_TEST(test_format_errors);
    RUN_TEST(test_hp_and_load);
    RUN_TEST(test_unknown_forms);
    return UNITY_END();
}
