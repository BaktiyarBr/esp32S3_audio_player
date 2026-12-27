// MD5 and Last.fm's signature (E-4), the request bodies, the answers.
#include <stdlib.h>
#include <string.h>

#include "aka_scrobble_api.h"
#include "aka_scrobble_port.h"
#include "unity.h"

void *aka_scrobble_port_alloc(size_t bytes)
{
    return calloc(1, bytes);
}

void aka_scrobble_port_free(void *memory)
{
    free(memory);
}

void setUp(void) {}
void tearDown(void) {}

static const char *md5(const char *text)
{
    static char hex[AKA_SCROBBLE_MD5_HEX_BYTES];
    aka_scrobble_md5_hex(text, strlen(text), hex);
    return hex;
}

// The test suite of RFC 1321.
static void test_md5_matches_the_rfc(void)
{
    TEST_ASSERT_EQUAL_STRING("d41d8cd98f00b204e9800998ecf8427e", md5(""));
    TEST_ASSERT_EQUAL_STRING("0cc175b9c0f1b6a831c399e269772661", md5("a"));
    TEST_ASSERT_EQUAL_STRING("900150983cd24fb0d6963f7d28e17f72", md5("abc"));
    TEST_ASSERT_EQUAL_STRING("f96b697d7cb7938d525a2f31aaf161d0", md5("message digest"));
    TEST_ASSERT_EQUAL_STRING("c3fcd3d76192e4007dfb496cca67e13b",
                             md5("abcdefghijklmnopqrstuvwxyz"));
    TEST_ASSERT_EQUAL_STRING("d174ab98d277d9f5a5611c2c9f419d9f",
                             md5("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                                 "0123456789"));
    TEST_ASSERT_EQUAL_STRING("57edf4a22be3c955ac49da2e2107b67a",
                             md5("1234567890123456789012345678901234567890"
                                 "1234567890123456789012345678901234567890"));
}

// The example of https://www.last.fm/api/authspec: the joined text is
// "api_keyxxxxxxxxxxmethodauth.getSessiontokenyyyyyyilovecher" (its digest from
// Python's hashlib).
static void test_signature_of_the_documented_example(void)
{
    aka_scrobble_param_t params[] = {{"token", "yyyyyy"},
                                     {"method", "auth.getSession"},
                                     {"api_key", "xxxxxxxxxx"}};
    char scratch[128];
    char hex[AKA_SCROBBLE_MD5_HEX_BYTES];
    TEST_ASSERT_TRUE(
        aka_scrobble_signature(params, 3, "ilovecher", scratch, sizeof(scratch), hex));
    TEST_ASSERT_EQUAL_STRING("api_keyxxxxxxxxxxmethodauth.getSessiontokenyyyyyyilovecher",
                             scratch);
    TEST_ASSERT_EQUAL_STRING("b87d61da3cda91a8b6746c4aef55d6f8", hex);
    TEST_ASSERT_FALSE(aka_scrobble_signature(params, 3, "ilovecher", scratch, 20, hex));
}

static aka_scrobble_config_t config(void)
{
    return (aka_scrobble_config_t){
        .lb_token = "LBT", .lastfm_session = "SK", .lastfm_key = "KEY",
        .lastfm_secret = "SECRET"};
}

static const aka_scrobble_entry_t TWO[] = {
    {.artist = "Ak\xc3\xb6", .title = "Song", .album = "B", .start = 1700000000},
    {.artist = "C", .title = "D", .start = 1700000300},
};

static void test_lastfm_form_is_signed_and_encoded(void)
{
    static char body[4096];
    static char scratch[4096];
    const aka_scrobble_config_t c = config();
    const size_t length =
        aka_scrobble_body_lastfm(&c, TWO, 2, false, body, scratch, sizeof(body));
    TEST_ASSERT_EQUAL(strlen(body), length);
    TEST_ASSERT_NOT_NULL(strstr(body, "method=track.scrobble&"));
    TEST_ASSERT_NOT_NULL(strstr(body, "artist%5B0%5D=Ak%C3%B6&"));
    TEST_ASSERT_NOT_NULL(strstr(body, "timestamp%5B1%5D=1700000300&"));
    // Python: md5 of the sorted names and values, then the secret.
    TEST_ASSERT_NOT_NULL(
        strstr(body, "&api_sig=45ba8449ec6e60b30db319ad03e9016e&format=json"));
    TEST_ASSERT_NULL(strstr(body, "SECRET"));
    TEST_ASSERT_EQUAL(0, aka_scrobble_body_lastfm(&c, TWO, 2, false, body, scratch, 100));
}

static void test_now_playing_has_no_index_and_no_time(void)
{
    static char body[4096];
    static char scratch[4096];
    const aka_scrobble_config_t c = config();
    TEST_ASSERT_GREATER_THAN(
        0, aka_scrobble_body_lastfm(&c, TWO, 1, true, body, scratch, sizeof(body)));
    TEST_ASSERT_NOT_NULL(strstr(body, "method=track.updateNowPlaying&"));
    TEST_ASSERT_NOT_NULL(strstr(body, "&track=Song&"));
    TEST_ASSERT_NULL(strstr(body, "timestamp"));
}

static void test_listenbrainz_json(void)
{
    static char body[2048];
    TEST_ASSERT_GREATER_THAN(0, aka_scrobble_body_lb(TWO, 2, false, body, sizeof(body)));
    TEST_ASSERT_EQUAL_STRING(
        "{\"listen_type\":\"import\",\"payload\":["
        "{\"listened_at\":1700000000,\"track_metadata\":{\"artist_name\":\"Ak\xc3\xb6\","
        "\"track_name\":\"Song\",\"release_name\":\"B\",\"additional_info\":"
        "{\"submission_client\":\"aka_walkman\"}}},"
        "{\"listened_at\":1700000300,\"track_metadata\":{\"artist_name\":\"C\","
        "\"track_name\":\"D\",\"additional_info\":{\"submission_client\":\"aka_walkman\"}}}]}",
        body);
    TEST_ASSERT_GREATER_THAN(0, aka_scrobble_body_lb(TWO, 1, false, body, sizeof(body)));
    TEST_ASSERT_NOT_NULL(strstr(body, "\"listen_type\":\"single\""));
    TEST_ASSERT_GREATER_THAN(0, aka_scrobble_body_lb(TWO, 1, true, body, sizeof(body)));
    TEST_ASSERT_NOT_NULL(strstr(body, "\"listen_type\":\"playing_now\""));
    TEST_ASSERT_NULL(strstr(body, "listened_at"));
    TEST_ASSERT_EQUAL(0, aka_scrobble_body_lb(TWO, 2, false, body, 60));
}

// A full batch of the longest entries fits the board's buffer.
static void test_the_largest_batch_fits(void)
{
    static aka_scrobble_entry_t entries[AKA_SCROBBLE_BATCH_MAX];
    static char body[AKA_SCROBBLE_BODY_BYTES];
    static char scratch[AKA_SCROBBLE_BODY_BYTES];
    for (int i = 0; i < AKA_SCROBBLE_BATCH_MAX; i++) {
        aka_scrobble_entry_t *entry = &entries[i];
        // Every byte of these is %XX in the form.
        memset(entry->artist, 0xc3, AKA_SCROBBLE_TEXT_BYTES - 1);
        memset(entry->title, 0xc3, AKA_SCROBBLE_TEXT_BYTES - 1);
        memset(entry->album, 0xc3, AKA_SCROBBLE_TEXT_BYTES - 1);
        entry->duration_s = 4000000000u;
        entry->start = 9000000000;
    }
    const aka_scrobble_config_t c = config();
    TEST_ASSERT_GREATER_THAN(0, aka_scrobble_body_lastfm(&c, entries, AKA_SCROBBLE_BATCH_MAX,
                                                         false, body, scratch, sizeof(body)));
    TEST_ASSERT_GREATER_THAN(0, aka_scrobble_body_lb(entries, AKA_SCROBBLE_BATCH_MAX, false,
                                                     body, sizeof(body)));
}

static void test_configured_needs_all_of_lastfm(void)
{
    aka_scrobble_config_t c = config();
    TEST_ASSERT_EQUAL(3, aka_scrobble_configured(&c));
    c.lastfm_secret[0] = '\0';
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_LB, aka_scrobble_configured(&c));
    c.lb_token[0] = '\0';
    TEST_ASSERT_EQUAL(0, aka_scrobble_configured(&c));
}

static void test_urls(void)
{
    aka_scrobble_config_t c = config();
    char url[200];
    aka_scrobble_url(&c, AKA_SCROBBLE_LB, url, sizeof(url));
    TEST_ASSERT_EQUAL_STRING("https://api.listenbrainz.org/1/submit-listens", url);
    aka_scrobble_url(&c, AKA_SCROBBLE_LASTFM, url, sizeof(url));
    TEST_ASSERT_EQUAL_STRING("https://ws.audioscrobbler.com/2.0/", url);
    strcpy(c.url, "http://10.0.0.2:8100/");
    aka_scrobble_url(&c, AKA_SCROBBLE_LB, url, sizeof(url));
    TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:8100/1/submit-listens", url);
}

static void test_answers(void)
{
    const unsigned lb = AKA_SCROBBLE_LB;
    const unsigned fm = AKA_SCROBBLE_LASTFM;
    unsigned ignored = 9;
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_OK, aka_scrobble_classify(lb, 200, "{}", &ignored));
    TEST_ASSERT_EQUAL(0, ignored);
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_REJECTED, aka_scrobble_classify(lb, 400, "", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_AUTH, aka_scrobble_classify(lb, 401, "", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_RETRY, aka_scrobble_classify(lb, 429, "", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_RETRY, aka_scrobble_classify(lb, 404, "", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_RETRY, aka_scrobble_classify(lb, 500, "", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_RETRY, aka_scrobble_classify(lb, 0, "", NULL));
    TEST_ASSERT_EQUAL(
        AKA_SCROBBLE_OK,
        aka_scrobble_classify(fm, 200,
                              "{\"scrobbles\":{\"scrobble\":{\"ignoredMessage\":{\"code\":\"1\"}},"
                              "\"@attr\":{\"ignored\":1,\"accepted\":0}}}",
                              &ignored));
    TEST_ASSERT_EQUAL(1, ignored);
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_AUTH, aka_scrobble_classify(
                                             fm, 403, "{\"message\":\"x\",\"error\":9}", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_REJECTED,
                      aka_scrobble_classify(fm, 400, "{\"error\":6}", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_RETRY,
                      aka_scrobble_classify(fm, 400, "{\"error\":29}", NULL));
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_RETRY,
                      aka_scrobble_classify(fm, 200, "{\"error\":16}", NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_md5_matches_the_rfc);
    RUN_TEST(test_signature_of_the_documented_example);
    RUN_TEST(test_lastfm_form_is_signed_and_encoded);
    RUN_TEST(test_now_playing_has_no_index_and_no_time);
    RUN_TEST(test_listenbrainz_json);
    RUN_TEST(test_the_largest_batch_fits);
    RUN_TEST(test_configured_needs_all_of_lastfm);
    RUN_TEST(test_urls);
    RUN_TEST(test_answers);
    return UNITY_END();
}
