// Who may change what: password, setup network, other web pages, wrong names.
#include <string.h>

#include "aka_web_access.h"
#include "unity.h"

// "u:test1234" and "u:wrong123"
#define RIGHT "Basic dTp0ZXN0MTIzNA=="
#define WRONG "Basic dTp3cm9uZzEyMw=="

static const char *const ADDRESSES[] = {"192.168.1.42", "192.168.4.1"};
static aka_web_guard_t guard;

void setUp(void)
{
    guard = (aka_web_guard_t){0};
}

void tearDown(void) {}

static aka_web_request_t write_of(const char *password, const char *authorization)
{
    return (aka_web_request_t){
        .host = "walkman.local",
        .authorization = authorization,
        .write = true,
        .password = password,
        .addresses = ADDRESSES,
        .address_count = 2,
    };
}

static aka_web_access_t ask(aka_web_request_t request, uint32_t now_ms)
{
    return aka_web_access(&request, &guard, now_ms);
}

static void test_read_only_without_a_password(void)
{
    aka_web_request_t request = write_of("", NULL);
    TEST_ASSERT_EQUAL_INT(AKA_WEB_NO_PASSWORD, ask(request, 0));
    request.authorization = RIGHT;
    TEST_ASSERT_EQUAL_INT(AKA_WEB_NO_PASSWORD, ask(request, 0));
    request.write = false;
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(request, 0));
}

static void test_open_over_the_setup_network(void)
{
    aka_web_request_t request = write_of("", NULL);
    request.from_setup_ap = true;
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(request, 0));
    // Once there is a password it counts there too.
    request.password = "test1234";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(request, 0));
}

static void test_wants_the_password(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(write_of("test1234", NULL), 0));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(write_of("test1234", WRONG), 0));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(write_of("test1234", RIGHT), 0));
    // A longer or shorter one with the same start is not it.
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(write_of("test12345", RIGHT), 0));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(write_of("test123", RIGHT), 0));
}

static void test_pauses_after_wrong_ones(void)
{
    for (int i = 0; i < AKA_WEB_TRIES; i++) {
        TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(write_of("test1234", WRONG), 1000));
    }
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PAUSED, ask(write_of("test1234", RIGHT), 2000));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(write_of("test1234", RIGHT), 1000 + AKA_WEB_PAUSE_MS));
}

static void test_no_header_is_not_a_try(void)
{
    for (int i = 0; i < 3 * AKA_WEB_TRIES; i++) {
        TEST_ASSERT_EQUAL_INT(AKA_WEB_ASK_PASSWORD, ask(write_of("test1234", NULL), 0));
    }
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(write_of("test1234", RIGHT), 0));
}

static void test_refuses_other_web_pages(void)
{
    aka_web_request_t request = write_of("test1234", RIGHT);
    request.origin = "http://walkman.local";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(request, 0));
    request.origin = "http://walkman.local:80";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(request, 0));
    request.origin = "http://evil.example";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_CROSS_SITE, ask(request, 0));
    request.origin = "http://walkman.local.evil.example";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_CROSS_SITE, ask(request, 0));
    request.origin = "null";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_CROSS_SITE, ask(request, 0));
    request.origin = NULL;
    request.fetch_site = "cross-site";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_CROSS_SITE, ask(request, 0));
    request.fetch_site = "same-origin";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(request, 0));
}

static void test_another_page_cannot_use_the_setup_network(void)
{
    aka_web_request_t request = write_of("", NULL);
    request.from_setup_ap = true;
    request.host = "192.168.4.1:8080";
    request.origin = "http://evil.example";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_CROSS_SITE, ask(request, 0));
    request.origin = "http://192.168.4.1:8080";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_ALLOW, ask(request, 0));
}

static void test_knows_its_names(void)
{
    static const char *const GOOD[] = {"walkman.local",  "WALKMAN.local.", "walkman",
                                       "walkman.lan:80", "192.168.1.42",   "192.168.4.1:8080"};
    static const char *const BAD[] = {"evil.example",
                                      "walkman.evil.example",
                                      "192.168.1.43",
                                      "walkman.local:x",
                                      "walkman.local@evil",
                                      "?",
                                      ""};
    for (size_t i = 0; i < sizeof(GOOD) / sizeof(GOOD[0]); i++) {
        TEST_ASSERT_TRUE_MESSAGE(aka_web_host_ok(GOOD[i], ADDRESSES, 2), GOOD[i]);
    }
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(aka_web_host_ok(BAD[i], ADDRESSES, 2), BAD[i]);
    }
    // Also for reading: a page under another name must not see anything.
    aka_web_request_t request = write_of("", NULL);
    request.write = false;
    request.host = "evil.example";
    TEST_ASSERT_EQUAL_INT(AKA_WEB_WRONG_HOST, ask(request, 0));
}

static void test_reads_a_basic_header(void)
{
    char out[16];
    TEST_ASSERT_TRUE(aka_web_basic_password(RIGHT, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("test1234", out);
    TEST_ASSERT_FALSE(aka_web_basic_password(NULL, out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_web_basic_password("Bearer abc", out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_web_basic_password("Basic ???", out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_web_basic_password("Basic dXNlcg==", out, sizeof(out))); // no ':'
    TEST_ASSERT_FALSE(aka_web_basic_password(RIGHT, out, 8));
    TEST_ASSERT_FALSE(aka_web_basic_password("Basic dTphAGI=", out, sizeof(out))); // a NUL
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_read_only_without_a_password);
    RUN_TEST(test_open_over_the_setup_network);
    RUN_TEST(test_wants_the_password);
    RUN_TEST(test_pauses_after_wrong_ones);
    RUN_TEST(test_no_header_is_not_a_try);
    RUN_TEST(test_refuses_other_web_pages);
    RUN_TEST(test_another_page_cannot_use_the_setup_network);
    RUN_TEST(test_knows_its_names);
    RUN_TEST(test_reads_a_basic_header);
    return UNITY_END();
}
