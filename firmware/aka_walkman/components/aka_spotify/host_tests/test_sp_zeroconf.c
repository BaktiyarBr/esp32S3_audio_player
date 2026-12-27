// The zeroconf web interface over real loopback sockets, with a made-up app at
// the other end.
#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "aka_sp_crypto.h"
#include "aka_sp_text.h"
#include "aka_sp_zeroconf.h"
#include "sp_fake.h"
#include "unity.h"

static aka_sp_identity_t identity;
static int listener;
static uint16_t port;
static char request[AKA_SP_ZC_REQUEST_MAX];
static aka_sp_creds_t creds;
static bool got;
static pthread_t server;
static char reply[4096];

static void *serve_one(void *arg)
{
    (void)arg;
    got = aka_sp_zc_serve(listener, &identity, 3000, request, &creds);
    return NULL;
}

void setUp(void)
{
    memset(&creds, 0, sizeof(creds));
    got = false;
    port = 0;
    listener = aka_sp_zc_listen(&port);
    TEST_ASSERT_TRUE(listener >= 0);
    TEST_ASSERT_EQUAL(0, pthread_create(&server, NULL, serve_one, NULL));
}

void tearDown(void)
{
    close(listener);
}

static int dial(void)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(port)};
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    TEST_ASSERT_EQUAL(0, connect(fd, (struct sockaddr *)&address, sizeof(address)));
    return fd;
}

// Sends, reads the whole answer into `reply` and waits for the server to finish.
static void exchange(const char *data, size_t len)
{
    const int fd = dial();
    // The server may refuse and close before all of it is out.
    (void)send(fd, data, len, MSG_NOSIGNAL);
    size_t at = 0;
    ssize_t n;
    while (at < sizeof(reply) - 1 && (n = recv(fd, reply + at, sizeof(reply) - 1 - at, 0)) > 0) {
        at += (size_t)n;
    }
    reply[at] = '\0';
    close(fd);
    pthread_join(server, NULL);
}

static void say(const char *text)
{
    exchange(text, strlen(text));
}

static void assert_status(const char *status)
{
    char line[64];
    snprintf(line, sizeof(line), "HTTP/1.1 %s", status);
    TEST_ASSERT_EQUAL_STRING_LEN(line, reply, strlen(line));
}

static void test_get_info_tells_who_the_player_is(void)
{
    say("GET /spotify_info?action=getInfo HTTP/1.1\r\nHost: x\r\n\r\n");
    assert_status("200");
    char key[AKA_SP_BASE64_SIZE(AKA_SP_DH_BYTES)];
    aka_sp_base64_encode(identity.public_key, sizeof(identity.public_key), key, sizeof(key));
    TEST_ASSERT_NOT_NULL(strstr(reply, key));
    TEST_ASSERT_NOT_NULL(strstr(reply, "\"remoteName\":\"aka_walkman\""));
    TEST_ASSERT_NOT_NULL(strstr(reply, "\"activeUser\":\"\""));
    TEST_ASSERT_NOT_NULL(strstr(reply, identity.device_id));
    TEST_ASSERT_FALSE(got);
    const char *json = strstr(reply, "\r\n\r\n") + 4;
    const char *length = strstr(reply, "Content-Length: ");
    TEST_ASSERT_EQUAL(strlen(json), atoi(length + 16));
}

static size_t encode_form_value(const char *text, char *out)
{
    size_t at = 0;
    for (; *text != '\0'; text++) {
        if (*text == '+' || *text == '/' || *text == '=') {
            at += (size_t)sprintf(out + at, "%%%02X", (unsigned char)*text);
        } else {
            out[at++] = *text;
        }
    }
    out[at] = '\0';
    return at;
}

// An "addUser" as the app sends it, with made-up credentials.
static size_t add_user(char *out, size_t size, bool damaged)
{
    uint8_t secret[AKA_SP_DH_BYTES] = {[0] = 1, [95] = 7};
    uint8_t public_key[AKA_SP_DH_BYTES];
    uint8_t shared[AKA_SP_DH_BYTES];
    size_t shared_len = 0;
    aka_sp_dh_public(secret, public_key);
    TEST_ASSERT_TRUE(aka_sp_dh_shared(secret, identity.public_key, AKA_SP_DH_BYTES, shared,
                                      &shared_len));
    static const uint8_t AUTH[] = {9, 8, 7, 6, 5};
    char blob[AKA_SP_BLOB_TEXT_MAX];
    sp_fake_blob(shared, shared_len, "made-up-user", identity.device_id, 1, AUTH, sizeof(AUTH),
                 blob, sizeof(blob));
    if (damaged) {
        blob[30] = blob[30] == 'A' ? 'B' : 'A';
    }
    char key[AKA_SP_BASE64_SIZE(AKA_SP_DH_BYTES)];
    aka_sp_base64_encode(public_key, sizeof(public_key), key, sizeof(key));
    char body[AKA_SP_ZC_BODY_MAX];
    char blob_field[2 * AKA_SP_BLOB_TEXT_MAX];
    char key_field[2 * sizeof(key)];
    encode_form_value(blob, blob_field);
    encode_form_value(key, key_field);
    const int b = snprintf(body, sizeof(body),
                           "action=addUser&userName=made-up-user&blob=%s&clientKey=%s"
                           "&deviceName=phone",
                           blob_field, key_field);
    const int n = snprintf(out, size,
                           "POST /spotify_info HTTP/1.1\r\nHost: x\r\n"
                           "content-LENGTH: %d\r\n\r\n%s",
                           b, body);
    return (size_t)n;
}

static void test_add_user_hands_over_the_credentials(void)
{
    char message[AKA_SP_ZC_REQUEST_MAX];
    const size_t len = add_user(message, sizeof(message), false);
    exchange(message, len);
    assert_status("200");
    TEST_ASSERT_TRUE(got);
    TEST_ASSERT_EQUAL_STRING("made-up-user", creds.user);
    TEST_ASSERT_EQUAL(5, creds.auth_len);
    TEST_ASSERT_EQUAL_UINT8(9, creds.auth[0]);
    // Nothing of the credentials comes back.
    TEST_ASSERT_NULL(strstr(reply, "made-up-user"));
}

static void test_a_damaged_blob_is_refused(void)
{
    char message[AKA_SP_ZC_REQUEST_MAX];
    const size_t len = add_user(message, sizeof(message), true);
    exchange(message, len);
    assert_status("400");
    TEST_ASSERT_FALSE(got);
}

static void test_a_wrong_path_is_not_found(void)
{
    say("GET /etc/passwd HTTP/1.1\r\n\r\n");
    assert_status("404");
}

static void test_other_methods_are_refused(void)
{
    say("DELETE /spotify_info HTTP/1.1\r\n\r\n");
    assert_status("405");
}

static void test_no_request_line_is_refused(void)
{
    say("nonsense\r\n\r\n");
    assert_status("400");
}

static void test_a_bad_client_key_is_refused(void)
{
    say("POST /spotify_info HTTP/1.1\r\nContent-Length: 49\r\n\r\n"
        "action=addUser&userName=a&blob=AAAA&clientKey=AA=");
    assert_status("400");
    TEST_ASSERT_FALSE(got);
}

static void test_a_long_body_is_refused_before_it_comes(void)
{
    say("POST /spotify_info HTTP/1.1\r\nContent-Length: 4097\r\n\r\n");
    assert_status("413");
}

static void test_a_length_that_overflows_is_refused(void)
{
    say("POST /spotify_info HTTP/1.1\r\nContent-Length: 99999999999999999999\r\n\r\n");
    assert_status("413");
}

static void test_two_lengths_are_refused(void)
{
    say("POST /spotify_info HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab");
    assert_status("400");
}

static void test_chunks_are_refused(void)
{
    say("POST /spotify_info HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n");
    assert_status("400");
}

static void test_an_endless_header_is_refused(void)
{
    char message[AKA_SP_ZC_HEADER_MAX + 16];
    memset(message, 'a', sizeof(message));
    memcpy(message, "GET / HTTP/1.1\r\nX: ", 19);
    exchange(message, AKA_SP_ZC_HEADER_MAX);
    // The answer may be lost with what was still unread.
    TEST_ASSERT_FALSE(got);
}

static void test_a_slow_client_is_dropped_in_time(void)
{
    const int fd = dial();
    struct timespec before, after;
    clock_gettime(CLOCK_MONOTONIC, &before);
    const char *text = "GET /spotify_info?action=getInfo HTTP/1.1\r\n";
    // A byte now and then: each one alone would pass a timeout per read.
    for (int i = 0; i < 40; i++) {
        if (send(fd, text + i, 1, MSG_NOSIGNAL) != 1) {
            break;
        }
        usleep(150 * 1000);
    }
    pthread_join(server, NULL);
    clock_gettime(CLOCK_MONOTONIC, &after);
    close(fd);
    TEST_ASSERT_FALSE(got);
    TEST_ASSERT_LESS_THAN(AKA_SP_ZC_CLIENT_MS / 1000 + 3, after.tv_sec - before.tv_sec);
}

static void test_cut_requests_are_never_read_past(void)
{
    char message[AKA_SP_ZC_REQUEST_MAX];
    const size_t len = add_user(message, sizeof(message), false);
    say("GET /spotify_info?action=getInfo HTTP/1.1\r\n\r\n"); // lets the thread end
    char out[AKA_SP_ZC_RESPONSE_MAX];
    // Cut before the last field that is used (the name of the phone is not).
    const size_t needed = (size_t)(strstr(message, "&deviceName") - message);
    for (size_t cut = 0; cut < needed; cut += 7) {
        char *part = malloc(cut + 1);
        memcpy(part, message, cut);
        TEST_ASSERT_LESS_OR_EQUAL(0, aka_sp_zc_length(part, cut));
        (void)aka_sp_zc_respond(&identity, part, cut, out, sizeof(out), &creds, &got);
        TEST_ASSERT_FALSE(got);
        free(part);
    }
    TEST_ASSERT_EQUAL((int)len, aka_sp_zc_length(message, len));
}

int main(void)
{
    snprintf(identity.device_id, sizeof(identity.device_id), "%s",
             "abcdefabcdefabcdefabcdefabcdefabcdefabcd");
    snprintf(identity.device_name, sizeof(identity.device_name), "%s", "aka_walkman");
    aka_sp_random(identity.secret, sizeof(identity.secret));
    aka_sp_dh_public(identity.secret, identity.public_key);
    UNITY_BEGIN();
    RUN_TEST(test_get_info_tells_who_the_player_is);
    RUN_TEST(test_add_user_hands_over_the_credentials);
    RUN_TEST(test_a_damaged_blob_is_refused);
    RUN_TEST(test_a_wrong_path_is_not_found);
    RUN_TEST(test_other_methods_are_refused);
    RUN_TEST(test_no_request_line_is_refused);
    RUN_TEST(test_a_bad_client_key_is_refused);
    RUN_TEST(test_a_long_body_is_refused_before_it_comes);
    RUN_TEST(test_a_length_that_overflows_is_refused);
    RUN_TEST(test_two_lengths_are_refused);
    RUN_TEST(test_chunks_are_refused);
    RUN_TEST(test_an_endless_header_is_refused);
    RUN_TEST(test_a_slow_client_is_dropped_in_time);
    RUN_TEST(test_cut_requests_are_never_read_past);
    return UNITY_END();
}
