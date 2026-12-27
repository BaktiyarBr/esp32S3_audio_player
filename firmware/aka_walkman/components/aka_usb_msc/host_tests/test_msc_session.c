// The order in which the card changes hands, against a fake port.
#include <string.h>

#include "aka_msc_session.h"
#include "host_log.h"
#include "unity.h"

#define SECTORS (30000u * 2048u) // 30000 MB

static char steps[256];
static esp_err_t open_result;
static esp_err_t usb_result;
static bool usb_stops;
static esp_err_t release_result;

static void step(const char *name)
{
    strcat(steps, name);
    strcat(steps, " ");
}

// Every step after the card is given up happens while the session owns it.
static void stop_player(void)
{
    TEST_ASSERT_TRUE(aka_msc_session_owns_card());
    step("stop_player");
}

static esp_err_t release_card(void)
{
    TEST_ASSERT_TRUE(aka_msc_session_owns_card());
    step("release");
    return release_result;
}

static esp_err_t open_card(uint32_t *sectors)
{
    step("open");
    *sectors = SECTORS;
    return open_result;
}

static void close_card(void)
{
    step("close");
}

static esp_err_t start_usb(uint32_t sectors)
{
    TEST_ASSERT_EQUAL_UINT32(SECTORS, sectors);
    step("start_usb");
    return usb_result;
}

static bool stop_usb(void)
{
    step("stop_usb");
    return usb_stops;
}

static void return_card(void)
{
    TEST_ASSERT_FALSE(aka_msc_session_owns_card()); // else the mount does nothing
    step("return");
}

static void show(bool on)
{
    step(on ? "show" : "hide");
}

static const aka_msc_port_t PORT = {
    .stop_player = stop_player,
    .release_card = release_card,
    .open_card = open_card,
    .close_card = close_card,
    .start_usb = start_usb,
    .stop_usb = stop_usb,
    .return_card = return_card,
    .show = show,
};

void setUp(void)
{
    usb_stops = true;
    (void)aka_msc_session_stop(&PORT);
    steps[0] = '\0';
    open_result = ESP_OK;
    usb_result = ESP_OK;
    release_result = ESP_OK;
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_start_gives_the_card_to_the_computer(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_msc_session_start(&PORT));
    TEST_ASSERT_EQUAL_STRING("stop_player release show open start_usb ", steps);
    TEST_ASSERT_TRUE(aka_msc_session_owns_card());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "I usb: msc ready size_mb=30000"));
}

static void test_stop_takes_it_back(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_msc_session_start(&PORT));
    steps[0] = '\0';
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_msc_session_stop(&PORT));
    TEST_ASSERT_EQUAL_STRING("stop_usb close return hide ", steps);
    TEST_ASSERT_FALSE(aka_msc_session_owns_card());
}

static void test_stop_when_off_does_nothing(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_msc_session_stop(&PORT));
    TEST_ASSERT_EQUAL_STRING("", steps);
}

static void test_no_card_gives_it_back(void)
{
    open_result = ESP_ERR_NOT_FOUND;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_msc_session_start(&PORT));
    TEST_ASSERT_EQUAL_STRING("stop_player release show open return hide ", steps);
    TEST_ASSERT_FALSE(aka_msc_session_owns_card());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "E usb: no card"));
}

// A file that stays open for writing: the computer does not get the card.
static void test_busy_card_is_not_handed_over(void)
{
    release_result = ESP_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_TIMEOUT, aka_msc_session_start(&PORT));
    TEST_ASSERT_EQUAL_STRING("stop_player release return hide ", steps);
    TEST_ASSERT_FALSE(aka_msc_session_owns_card());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "E usb: card busy"));
}

static void test_usb_failure_closes_and_gives_back(void)
{
    usb_result = ESP_ERR_NO_MEM;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NO_MEM, aka_msc_session_start(&PORT));
    TEST_ASSERT_EQUAL_STRING("stop_player release show open start_usb close return hide ",
                             steps);
    TEST_ASSERT_FALSE(aka_msc_session_owns_card());
}

// The player must not get a card that the computer may still be writing to.
static void test_stuck_usb_keeps_the_card(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_msc_session_start(&PORT));
    steps[0] = '\0';
    usb_stops = false;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_TIMEOUT, aka_msc_session_stop(&PORT));
    TEST_ASSERT_EQUAL_STRING("stop_usb ", steps);
    TEST_ASSERT_TRUE(aka_msc_session_owns_card());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_msc_session_start(&PORT));
    TEST_ASSERT_TRUE(aka_msc_session_owns_card());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_gives_the_card_to_the_computer);
    RUN_TEST(test_stop_takes_it_back);
    RUN_TEST(test_stop_when_off_does_nothing);
    RUN_TEST(test_no_card_gives_it_back);
    RUN_TEST(test_busy_card_is_not_handed_over);
    RUN_TEST(test_usb_failure_closes_and_gives_back);
    RUN_TEST(test_stuck_usb_keeps_the_card);
    return UNITY_END();
}
