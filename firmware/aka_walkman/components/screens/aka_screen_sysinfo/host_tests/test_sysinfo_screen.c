// The system information screen: what it hands to the looks' kit (ticket 056,
// E-3), over a stand-in for aka_diag.
#include <stdio.h>

#include "aka_diag.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static int rows_read; // by the stand-in; 0 while nothing has been read

void aka_diag_sysinfo_watch(void (*changed)(void))
{
    (void)changed;
}

bool aka_diag_sysinfo_get(aka_diag_sysinfo_t *out)
{
    *out = (aka_diag_sysinfo_t){0};
    return rows_read > 0;
}

bool aka_diag_sysinfo_row(const aka_diag_sysinfo_t *info, int row, char *out, size_t size)
{
    (void)info;
    snprintf(out, size, "Row %d", row);
    return row < rows_read;
}

static void show(int rows)
{
    rows_read = rows;
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("sysinfo"));
    aka_ui_redraw();
    fake_ui_pump();
}

void setUp(void)
{
    fake_ui_start();
    aka_look_set(AKA_LOOK_CASSETTE);
}

void tearDown(void) {}

static void test_says_that_it_is_reading(void)
{
    show(0);
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("System info", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Reading...", look_spy.text);
}

static void test_every_row_is_in_the_list_and_the_knob_scrolls(void)
{
    show(AKA_DIAG_SYSINFO_ROWS);
    TEST_ASSERT_EQUAL_INT(AKA_DIAG_SYSINFO_ROWS, look_spy.count);
    TEST_ASSERT_EQUAL_STRING("Row 0", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("Row 8", look_spy_row(8));
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 20);
    TEST_ASSERT_EQUAL_INT(AKA_DIAG_SYSINFO_ROWS - 1, look_spy.selected);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_says_that_it_is_reading);
    RUN_TEST(test_every_row_is_in_the_list_and_the_knob_scrolls);
    return UNITY_END();
}
