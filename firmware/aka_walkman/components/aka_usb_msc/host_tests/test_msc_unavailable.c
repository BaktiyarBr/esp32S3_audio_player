// Built with CONFIG_AKA_USB_AVAILABLE=n: the mode only says why it cannot start
// and touches neither the player nor the card.
#include <string.h>

#include "aka_msc_session.h"
#include "host_log.h"
#include "unity.h"

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_unavailable(void)
{
    const aka_msc_port_t port = {0}; // no step may be called
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_msc_session_start(&port));
    TEST_ASSERT_FALSE(aka_msc_session_owns_card());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "E usb: msc unavailable: "));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "docs/usb-feasibility.md"));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_msc_session_stop(&port));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_unavailable);
    return UNITY_END();
}
