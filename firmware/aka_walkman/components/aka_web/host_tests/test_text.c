// The JSON of the API and the XML and headers of WebDAV.
#include <string.h>

#include "aka_web_davxml.h"
#include "aka_web_json.h"
#include "unity.h"

static aka_web_json_member_t member;

void setUp(void) {}
void tearDown(void) {}

static int count_members(const char *text)
{
    aka_web_json_reader_t reader = {.at = text};
    int got = 0;
    int count = 0;
    while ((got = aka_web_json_next(&reader, &member)) == 1) {
        count++;
    }
    return got == 0 ? count : -1;
}

static void test_reads_a_flat_object(void)
{
    TEST_ASSERT_EQUAL_INT(0, count_members(" { } "));
    TEST_ASSERT_EQUAL_INT(3, count_members("{\"a\":1,\"b\":\"x\", \"c\" : true}"));
    TEST_ASSERT_TRUE(aka_web_json_find("{\"volume\":35}", "volume", &member));
    TEST_ASSERT_EQUAL_STRING("35", member.value);
    TEST_ASSERT_EQUAL_INT(AKA_WEB_JSON_NUMBER, member.type);
    TEST_ASSERT_TRUE(aka_web_json_find("{\"a\":false,\"b\":-1.5}", "a", &member));
    TEST_ASSERT_EQUAL_STRING("0", member.value);
    TEST_ASSERT_TRUE(
        aka_web_json_find("{\"p\":\"a\\\"b\\\\c\\/\\u00e9\\ud83c\\udfb5\"}", "p", &member));
    TEST_ASSERT_EQUAL_STRING("a\"b\\c/é🎵", member.value);
    TEST_ASSERT_FALSE(aka_web_json_find("{\"a\":1}", "b", &member));
}

static void test_refuses_what_is_not_flat_and_sound(void)
{
    static const char *const BAD[] = {
        "",
        "[1]",
        "{",
        "{\"a\":1",
        "{\"a\":1,}",
        "{\"a\" 1}",
        "{\"a\":{}}",
        "{\"a\":[1]}",
        "{\"a\":null}",
        "{\"a\":1}x",
        "{a:1}",
        "{\"a\":\"x}",
        "{\"a\":\"\\x\"}",
        "{\"a\":\"\\u0000\"}",
        "{\"a\":\"\\udc00\"}",
    };
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, count_members(BAD[i]), BAD[i]);
    }
    char long_key[64] = "{\"";
    memset(long_key + 2, 'k', 40);
    strcpy(long_key + 42, "\":1}");
    TEST_ASSERT_EQUAL_INT(-1, count_members(long_key));
}

static void test_writes_strings(void)
{
    char out[32];
    TEST_ASSERT_TRUE(aka_web_json_escape("a\"b\\c\n", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c\\u000a", out);
    TEST_ASSERT_FALSE(aka_web_json_escape("abcd", out, 4));
    TEST_ASSERT_EQUAL_STRING("", out);
}

static void test_writes_a_propfind_entry(void)
{
    char out[1024];
    const aka_web_dav_item_t item = {
        .path = "/sdcard/A & B/<x>.mp3", .bytes = 1234, .modified = 784903526};
    TEST_ASSERT_TRUE(aka_web_dav_response(&item, out, sizeof(out)));
    TEST_ASSERT_NOT_NULL(strstr(out, "<D:href>/dav/A%20%26%20B/%3Cx%3E.mp3</D:href>"));
    TEST_ASSERT_NOT_NULL(strstr(out, "<D:displayname>&lt;x&gt;.mp3</D:displayname>"));
    TEST_ASSERT_NOT_NULL(strstr(out, "<D:getcontentlength>1234</D:getcontentlength>"));
    TEST_ASSERT_NOT_NULL(strstr(out, "Tue, 15 Nov 1994 12:45:26 GMT"));
    TEST_ASSERT_FALSE(aka_web_dav_response(&item, out, 40));
    const aka_web_dav_item_t card = {
        .path = "/sdcard", .folder = true, .quota = true, .used = 5, .unused = 7};
    TEST_ASSERT_TRUE(aka_web_dav_response(&card, out, sizeof(out)));
    TEST_ASSERT_NOT_NULL(strstr(out, "<D:href>/dav/</D:href>"));
    TEST_ASSERT_NOT_NULL(strstr(out, "<D:collection/>"));
    TEST_ASSERT_NOT_NULL(strstr(out, "<D:quota-available-bytes>7</D:quota-available-bytes>"));
}

static char path[AKA_WEB_PATH_MAX];
static aka_web_path_t made;

static bool destination(const char *header)
{
    return aka_web_dav_destination(header, "walkman.local", path, &made);
}

static void test_reads_a_destination(void)
{
    TEST_ASSERT_TRUE(destination("http://walkman.local/dav/a%20b/c"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_OK, made);
    TEST_ASSERT_EQUAL_STRING("/sdcard/a b/c", path);
    TEST_ASSERT_TRUE(destination("http://walkman.local:80/dav/c"));
    TEST_ASSERT_FALSE(destination("http://walkman.local:8080/dav/c"));
    TEST_ASSERT_TRUE(destination("/dav/x"));
    TEST_ASSERT_EQUAL_STRING("/sdcard/x", path);
    TEST_ASSERT_TRUE(destination("/dav/%2e%2e/x"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_BAD, made);
    TEST_ASSERT_TRUE(destination("/dav/.aka/x"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_FORBIDDEN, made);
    TEST_ASSERT_FALSE(destination("http://evil.example/dav/x"));
    TEST_ASSERT_FALSE(destination("http://walkman.local.evil.example/dav/x"));
    TEST_ASSERT_FALSE(destination("/davx/x"));
    TEST_ASSERT_FALSE(destination("/api/x"));
    TEST_ASSERT_FALSE(destination("/dav/%zz"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reads_a_flat_object);
    RUN_TEST(test_refuses_what_is_not_flat_and_sound);
    RUN_TEST(test_writes_strings);
    RUN_TEST(test_writes_a_propfind_entry);
    RUN_TEST(test_reads_a_destination);
    return UNITY_END();
}
