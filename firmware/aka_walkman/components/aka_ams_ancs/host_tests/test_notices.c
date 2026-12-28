// From a notification source packet to the notice: what is asked for, the
// switches of the settings menu, and that no text reaches the log.
#include <stdio.h>
#include <string.h>

#include "aka_phone_alert.h"
#include "aka_phone_priv.h"
#include "aka_settings.h"
#include "host_log.h"
#include "unity.h"

enum { SOURCE = 10, DATA = 20, CONTROL = 30 };

static aka_phone_t phone;
static uint8_t request[AKA_PHONE_WRITE_BYTES];
static size_t request_length;
static int requests;
static int shown;
static char app[64], heading[AKA_PHONE_ALERT_HEADING_BYTES], body[AKA_PHONE_ALERT_BODY_BYTES];
static int32_t calls_on, messages_on;
static bool waiting;
static bool urgent;

bool aka_phone_gatt_write(uint16_t handle, aka_phone_write_tag_t tag, const void *data,
                          size_t length)
{
    if (handle == CONTROL && tag == AKA_PHONE_WRITE_REQUEST) {
        memcpy(request, data, length);
        request_length = length;
        requests++;
    }
    return true;
}

void aka_phone_link_deadline(bool running)
{
    waiting = running;
}

void aka_phone_alert_show(const char *a, const char *h, const char *b, bool u)
{
    urgent = u;
    snprintf(app, sizeof(app), "%s", a);
    snprintf(heading, sizeof(heading), "%s", h);
    snprintf(body, sizeof(body), "%s", b);
    shown++;
}

esp_err_t aka_settings_get_int(const char *key, int32_t *out)
{
    *out = strcmp(key, "ntf_calls") == 0  ? calls_on
           : strcmp(key, "ntf_msgs") == 0 ? messages_on
                                          : 0;
    return ESP_OK;
}

void setUp(void)
{
    phone = (aka_phone_t){0};
    phone.gatt.chr[AKA_PHONE_ANCS_SOURCE] = (aka_phone_chr_t){SOURCE, SOURCE + 1};
    phone.gatt.chr[AKA_PHONE_ANCS_DATA] = (aka_phone_chr_t){DATA, DATA + 1};
    phone.gatt.chr[AKA_PHONE_ANCS_CONTROL] = (aka_phone_chr_t){CONTROL, 0};
    requests = shown = 0;
    calls_on = messages_on = 1;
    waiting = false;
    aka_host_log_reset();
}

void tearDown(void) {}

static void event(uint8_t category, uint8_t uid)
{
    const uint8_t packet[] = {0, 0, category, 1, uid, 0, 0, 0};
    aka_phone_ancs_notified(&phone, SOURCE, packet, sizeof(packet));
}

static size_t attribute(uint8_t *at, uint8_t id, const char *text)
{
    const size_t length = strlen(text);
    at[0] = id;
    at[1] = (uint8_t)length;
    at[2] = 0;
    memcpy(at + 3, text, length);
    return length + 3;
}

static void answer(uint8_t uid, const char *id, const char *title, const char *message)
{
    uint8_t packet[256] = {0, uid, 0, 0, 0};
    size_t length = 5;
    length += attribute(packet + length, 0, id);
    length += attribute(packet + length, 1, title);
    length += attribute(packet + length, 3, message);
    aka_phone_ancs_notified(&phone, DATA, packet, length);
}

static void app_answer(const char *id, const char *name)
{
    uint8_t packet[128] = {1};
    size_t length = 1 + strlen(id) + 1;
    memcpy(packet + 1, id, strlen(id) + 1);
    length += attribute(packet + length, 0, name);
    aka_phone_ancs_notified(&phone, DATA, packet, length);
}

static void test_an_incoming_call_is_shown_with_app_and_caller(void)
{
    event(AKA_ANCS_INCOMING_CALL, 5);
    TEST_ASSERT_EQUAL(1, requests);
    TEST_ASSERT_TRUE(waiting);
    answer(5, "com.apple.mobilephone", "Ann", "Incoming Call");
    TEST_ASSERT_EQUAL(2, requests); // the app's name
    app_answer("com.apple.mobilephone", "Phone");
    TEST_ASSERT_EQUAL(1, shown);
    TEST_ASSERT_EQUAL_STRING("Phone", app);
    TEST_ASSERT_EQUAL_STRING("call from Ann", heading);
    TEST_ASSERT_TRUE(urgent);
    TEST_ASSERT_EQUAL_STRING("", body);
    TEST_ASSERT_FALSE(waiting);
}

static void test_a_message_and_a_remembered_app(void)
{
    event(AKA_ANCS_SOCIAL, 1);
    answer(1, "a.sms", "Bob", "See you");
    app_answer("a.sms", "Messages");
    event(AKA_ANCS_SOCIAL, 2);
    answer(2, "a.sms", "Cleo", "Secret words");
    TEST_ASSERT_EQUAL(2, shown);
    TEST_ASSERT_EQUAL(3, requests); // the name was not asked again
    TEST_ASSERT_EQUAL_STRING("Cleo", heading);
    TEST_ASSERT_EQUAL_STRING("Secret words", body);
    TEST_ASSERT_FALSE(urgent);
}

static void test_no_text_reaches_the_log(void)
{
    event(AKA_ANCS_INCOMING_CALL, 5);
    answer(5, "a.phone", "Zelda", "Incoming Call");
    app_answer("a.phone", "Telephone");
    TEST_ASSERT_EQUAL(1, shown);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "Zelda"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "Telephone"));
}

static void test_a_switched_off_group_is_not_asked_about(void)
{
    calls_on = 0;
    event(AKA_ANCS_INCOMING_CALL, 5);
    event(AKA_ANCS_MISSED_CALL, 6);
    event(AKA_ANCS_EMAIL, 7); // off by default
    TEST_ASSERT_EQUAL(0, requests);
    event(AKA_ANCS_SOCIAL, 8);
    TEST_ASSERT_EQUAL(1, requests);
}

static void test_a_call_goes_ahead_of_waiting_messages(void)
{
    for (uint8_t uid = 1; uid <= AKA_PHONE_WAITING_MAX + 3; uid++) {
        event(AKA_ANCS_SOCIAL, uid);
    }
    TEST_ASSERT_EQUAL(AKA_PHONE_WAITING_MAX, phone.notify.count);
    event(AKA_ANCS_INCOMING_CALL, 100);
    answer(1, "", "first", "");
    TEST_ASSERT_EQUAL_UINT32(100, phone.notify.current.uid);
}

static void test_a_request_without_an_answer_does_not_block_the_next(void)
{
    event(AKA_ANCS_SOCIAL, 1);
    event(AKA_ANCS_SOCIAL, 2);
    aka_phone_ancs_failed(&phone);
    TEST_ASSERT_EQUAL(2, requests);
    TEST_ASSERT_EQUAL_UINT8(2, request[1]);
    answer(2, "a.sms", "Bob", "Hi");
    aka_phone_ancs_failed(&phone); // no name for the app
    TEST_ASSERT_EQUAL(1, shown);
    TEST_ASSERT_EQUAL_STRING("", app);
    TEST_ASSERT_EQUAL_STRING("Bob", heading);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_an_incoming_call_is_shown_with_app_and_caller);
    RUN_TEST(test_a_message_and_a_remembered_app);
    RUN_TEST(test_no_text_reaches_the_log);
    RUN_TEST(test_a_switched_off_group_is_not_asked_about);
    RUN_TEST(test_a_call_goes_ahead_of_waiting_messages);
    RUN_TEST(test_a_request_without_an_answer_does_not_block_the_next);
    return UNITY_END();
}
