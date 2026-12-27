// E-2: notification source and data source packets of an incoming call and of
// a message, laid out as Apple's ANCS specification gives them.
#include <string.h>

#include "aka_ancs.h"
#include "unity.h"

static aka_ancs_response_t response;
static aka_ancs_notification_t notification;

void setUp(void)
{
    aka_ancs_response_reset(&response);
    notification = (aka_ancs_notification_t){0};
}

void tearDown(void) {}

// Added, important; incoming call; one of them; uid 0x01020304.
static const uint8_t CALL_SOURCE[] = {0, 0x02, 1, 1, 0x04, 0x03, 0x02, 0x01};
// Added; social (a message); two; uid 7.
static const uint8_t MESSAGE_SOURCE[] = {0, 0x00, 4, 2, 7, 0, 0, 0};

static const uint8_t CALL_DATA[] = {
    0, 0x04, 0x03, 0x02, 0x01,
    0, 21, 0, 'c', 'o', 'm', '.', 'a', 'p', 'p', 'l', 'e', '.', 'm', 'o', 'b', 'i', 'l', 'e',
    'p', 'h', 'o', 'n', 'e',
    1, 3, 0, 'A', 'n', 'n',
    3, 13, 0, 'I', 'n', 'c', 'o', 'm', 'i', 'n', 'g', ' ', 'C', 'a', 'l', 'l'};

// The second packet starts in the middle of an attribute.
static const uint8_t MESSAGE_DATA_1[] = {
    0, 7, 0, 0, 0,
    0, 19, 0, 'c', 'o', 'm', '.', 'a', 'p', 'p', 'l', 'e', '.', 'M', 'o', 'b', 'i', 'l', 'e',
    'S', 'M', 'S',
    1, 3, 0, 'B'};
static const uint8_t MESSAGE_DATA_2[] = {
    'o', 'b', 3, 9, 0, 'S', 'e', 'e', ' ', 'y', 'o', 'u', ' ', '6'};

static void test_source_of_a_call_and_of_a_message(void)
{
    aka_ancs_event_t event;
    TEST_ASSERT_TRUE(aka_ancs_parse_source(CALL_SOURCE, sizeof(CALL_SOURCE), &event));
    TEST_ASSERT_EQUAL_UINT8(AKA_ANCS_INCOMING_CALL, event.category);
    TEST_ASSERT_EQUAL_UINT32(0x01020304, event.uid);
    TEST_ASSERT_TRUE(aka_ancs_wanted(&event));
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_GROUP_CALLS, aka_ancs_group(event.category));
    TEST_ASSERT_TRUE(aka_ancs_parse_source(MESSAGE_SOURCE, sizeof(MESSAGE_SOURCE), &event));
    TEST_ASSERT_EQUAL_UINT8(AKA_ANCS_SOCIAL, event.category);
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_GROUP_MESSAGES, aka_ancs_group(event.category));
    TEST_ASSERT_FALSE(aka_ancs_parse_source(CALL_SOURCE, 7, &event));
}

static void test_which_events_are_shown(void)
{
    aka_ancs_event_t event = {.added = true, .category = AKA_ANCS_SOCIAL};
    TEST_ASSERT_TRUE(aka_ancs_wanted(&event));
    event.silent = true;
    TEST_ASSERT_FALSE(aka_ancs_wanted(&event));
    event.category = AKA_ANCS_INCOMING_CALL;
    TEST_ASSERT_TRUE(aka_ancs_wanted(&event));
    event.preexisting = true;
    TEST_ASSERT_FALSE(aka_ancs_wanted(&event));
    event = (aka_ancs_event_t){.added = false, .category = AKA_ANCS_SOCIAL};
    TEST_ASSERT_FALSE(aka_ancs_wanted(&event));
}

static void test_call_app_title_and_message(void)
{
    TEST_ASSERT_TRUE(aka_ancs_response_add(&response, CALL_DATA, sizeof(CALL_DATA)));
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_DONE, aka_ancs_parse_notification(&response, 0x01020304,
                                                                     &notification));
    TEST_ASSERT_EQUAL_STRING("com.apple.mobilephone", notification.app_id);
    TEST_ASSERT_EQUAL_STRING("Ann", notification.title);
    TEST_ASSERT_EQUAL_STRING("Incoming Call", notification.message);
}

static void test_message_in_two_packets(void)
{
    aka_ancs_response_add(&response, MESSAGE_DATA_1, sizeof(MESSAGE_DATA_1));
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_MORE,
                          aka_ancs_parse_notification(&response, 7, &notification));
    aka_ancs_response_add(&response, MESSAGE_DATA_2, sizeof(MESSAGE_DATA_2));
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_DONE,
                          aka_ancs_parse_notification(&response, 7, &notification));
    TEST_ASSERT_EQUAL_STRING("com.apple.MobileSMS", notification.app_id);
    TEST_ASSERT_EQUAL_STRING("Bob", notification.title);
    TEST_ASSERT_EQUAL_STRING("See you 6", notification.message);
}

static void test_answer_to_something_else_is_refused(void)
{
    aka_ancs_response_add(&response, CALL_DATA, sizeof(CALL_DATA));
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_BAD,
                          aka_ancs_parse_notification(&response, 8, &notification));
}

static void test_a_length_that_cannot_arrive_is_refused(void)
{
    static const uint8_t huge[] = {0, 7, 0, 0, 0, 0, 0xff, 0xff, 'x'};
    aka_ancs_response_add(&response, huge, sizeof(huge));
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_BAD,
                          aka_ancs_parse_notification(&response, 7, &notification));
}

static void test_too_much_data_is_refused(void)
{
    static const uint8_t block[AKA_ANCS_RESPONSE_BYTES] = {0};
    TEST_ASSERT_TRUE(aka_ancs_response_add(&response, block, sizeof(block)));
    TEST_ASSERT_FALSE(aka_ancs_response_add(&response, block, 1));
}

static void test_requests(void)
{
    uint8_t request[AKA_ANCS_REQUEST_BYTES];
    static const uint8_t wanted[] = {0, 7, 0, 0, 0, 0, 1, 63, 0, 3, 191, 0};
    TEST_ASSERT_EQUAL_size_t(sizeof(wanted),
                             aka_ancs_request_notification(7, request, sizeof(request)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(wanted, request, sizeof(wanted));
    static const uint8_t app[] = {1, 'a', '.', 'b', 0, 0};
    TEST_ASSERT_EQUAL_size_t(sizeof(app),
                             aka_ancs_request_app("a.b", request, sizeof(request)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(app, request, sizeof(app));
    TEST_ASSERT_EQUAL_size_t(0, aka_ancs_request_app("a.b", request, 5));
}

static void test_app_name(void)
{
    static const uint8_t data[] = {1, 'a', '.', 'b', 0, 0, 8, 0,
                                   'M', 'e', 's', 's', 'a', 'g', 'e', 's'};
    char name[AKA_ANCS_APP_NAME_BYTES] = "";
    aka_ancs_response_add(&response, data, 10);
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_MORE, aka_ancs_parse_app(&response, "a.b", name));
    aka_ancs_response_add(&response, data + 10, sizeof(data) - 10);
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_DONE, aka_ancs_parse_app(&response, "a.b", name));
    TEST_ASSERT_EQUAL_STRING("Messages", name);
    TEST_ASSERT_EQUAL_INT(AKA_ANCS_BAD, aka_ancs_parse_app(&response, "a.c", name));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_source_of_a_call_and_of_a_message);
    RUN_TEST(test_which_events_are_shown);
    RUN_TEST(test_call_app_title_and_message);
    RUN_TEST(test_message_in_two_packets);
    RUN_TEST(test_answer_to_something_else_is_refused);
    RUN_TEST(test_a_length_that_cannot_arrive_is_refused);
    RUN_TEST(test_too_much_data_is_refused);
    RUN_TEST(test_requests);
    RUN_TEST(test_app_name);
    return UNITY_END();
}
