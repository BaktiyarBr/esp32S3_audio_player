// What a phone sends to the portal and its name server.
#include <string.h>

#include "aka_wifi_portal.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_reads_form_fields(void)
{
    const char *body = "ssid=My+home&other=&pass=p%26ss%3Dword+1";
    char value[64];
    TEST_ASSERT_TRUE(aka_wifi_form_field(body, "ssid", value, sizeof(value)));
    TEST_ASSERT_EQUAL_STRING("My home", value);
    TEST_ASSERT_TRUE(aka_wifi_form_field(body, "pass", value, sizeof(value)));
    TEST_ASSERT_EQUAL_STRING("p&ss=word 1", value);
    TEST_ASSERT_TRUE(aka_wifi_form_field(body, "other", value, sizeof(value)));
    TEST_ASSERT_EQUAL_STRING("", value);
    TEST_ASSERT_FALSE(aka_wifi_form_field(body, "ss", value, sizeof(value)));
}

static void test_rejects_broken_or_long_fields(void)
{
    char value[5];
    TEST_ASSERT_FALSE(aka_wifi_form_field("a=12345", "a", value, sizeof(value)));
    TEST_ASSERT_EQUAL_STRING("", value);
    TEST_ASSERT_FALSE(aka_wifi_form_field("a=%", "a", value, sizeof(value)));
    TEST_ASSERT_FALSE(aka_wifi_form_field("a=%4", "a", value, sizeof(value)));
    TEST_ASSERT_FALSE(aka_wifi_form_field("a=%zz", "a", value, sizeof(value)));
    TEST_ASSERT_FALSE(aka_wifi_form_field("a=%00", "a", value, sizeof(value)));
    TEST_ASSERT_TRUE(aka_wifi_form_field("a=1234", "a", value, sizeof(value)));
}

static void test_a_network_name_cannot_add_markup(void)
{
    char out[512];
    const size_t length = aka_wifi_page_choice("<b>\"'&", out, sizeof(out));
    TEST_ASSERT_EQUAL_UINT(strlen(out), length);
    TEST_ASSERT_NULL(strstr(out, "<b>"));
    TEST_ASSERT_NOT_NULL(strstr(out, "value=\"&lt;b&gt;&quot;&#39;&amp;\""));
    char small[8];
    aka_wifi_html_escape("ab<cd", small, sizeof(small));
    TEST_ASSERT_EQUAL_STRING("ab&lt;c", small);
}

// id 0x1234, one question for "a.io" of the given type.
static size_t question(uint8_t *out, uint8_t type)
{
    const uint8_t query[] = {0x12, 0x34, 0x01, 0x00, 0,   1,   0, 0, 0,    0, 0,
                             0,    1,    'a',  2,    'i', 'o', 0, 0, type, 0, 1};
    memcpy(out, query, sizeof(query));
    return sizeof(query);
}

static void test_every_name_is_the_player(void)
{
    uint8_t query[64];
    uint8_t reply[64];
    const size_t length = question(query, 1);
    const uint32_t ip = 0x0104a8c0; // 192.168.4.1
    const size_t size = aka_wifi_dns_reply(query, length, ip, reply, sizeof(reply));
    TEST_ASSERT_EQUAL_UINT(length + 16, size);
    TEST_ASSERT_EQUAL_HEX8(0x12, reply[0]);
    TEST_ASSERT_EQUAL_HEX8(0x85, reply[2]);
    TEST_ASSERT_EQUAL_UINT8(1, reply[7]);
    const uint8_t address[] = {192, 168, 4, 1};
    TEST_ASSERT_EQUAL_MEMORY(address, reply + size - 4, 4);
}

static void test_another_kind_of_question_gets_an_empty_answer(void)
{
    uint8_t query[64];
    uint8_t reply[64];
    const size_t length = question(query, 28); // AAAA
    TEST_ASSERT_EQUAL_UINT(length, aka_wifi_dns_reply(query, length, 1, reply, sizeof(reply)));
    TEST_ASSERT_EQUAL_UINT8(0, reply[7]);
}

static void test_damaged_queries_are_not_answered(void)
{
    uint8_t query[64];
    uint8_t reply[64];
    const size_t length = question(query, 1);
    for (size_t short_of = 0; short_of < length; short_of++) {
        TEST_ASSERT_EQUAL_UINT(0, aka_wifi_dns_reply(query, short_of, 1, reply, sizeof(reply)));
    }
    TEST_ASSERT_EQUAL_UINT(0, aka_wifi_dns_reply(query, length, 1, reply, length));
    query[12] = 0xc0; // a pointer where a name belongs
    TEST_ASSERT_EQUAL_UINT(0, aka_wifi_dns_reply(query, length, 1, reply, sizeof(reply)));
    query[12] = 60; // runs past the end
    TEST_ASSERT_EQUAL_UINT(0, aka_wifi_dns_reply(query, length, 1, reply, sizeof(reply)));
    question(query, 1);
    query[2] = 0x80; // an answer, not a question
    TEST_ASSERT_EQUAL_UINT(0, aka_wifi_dns_reply(query, length, 1, reply, sizeof(reply)));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reads_form_fields);
    RUN_TEST(test_rejects_broken_or_long_fields);
    RUN_TEST(test_a_network_name_cannot_add_markup);
    RUN_TEST(test_every_name_is_the_player);
    RUN_TEST(test_another_kind_of_question_gets_an_empty_answer);
    RUN_TEST(test_damaged_queries_are_not_answered);
    return UNITY_END();
}
