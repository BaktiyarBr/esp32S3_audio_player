// A stream from connect to close over a scripted network (ticket 041, FR-1,
// FR-4, FR-5). The fake clock moves when something waits, and the producer runs
// inside those waits, as its task would beside the reader.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_stream_core.h"
#include "host_log.h"
#include "unity.h"

#define MP3 417
#define CONNECTIONS 8

typedef struct {
    aka_stream_error_t refuse; // the connect fails with this
    const uint8_t *data;       // the reply
    size_t len;
    bool closes; // after its last byte; else it goes silent
    // What happened.
    char request[512];
    char host[AKA_STREAM_HOST_MAX];
    size_t sent;
    size_t trickle; // at most this many bytes per 100 ms; 0: all at once
    uint32_t next_at;
    uint32_t opened_at;
} connection_t;

static struct {
    connection_t connections[CONNECTIONS];
    int opened;
    int open_now;
    uint32_t now;
    int allocations;
    aka_stream_t *task; // the stream whose producer runs
    bool stepping;
    int closed_calls;
    bool ran_out;
} fake;

// ---------------- the port ----------------

void *aka_stream_port_alloc(size_t bytes)
{
    fake.allocations++;
    return malloc(bytes);
}

void aka_stream_port_free(void *memory)
{
    fake.allocations -= memory != NULL ? 1 : 0;
    free(memory);
}

uint32_t aka_stream_port_now_ms(void)
{
    return fake.now;
}

static void produce(void)
{
    if (fake.task == NULL || fake.stepping) {
        return;
    }
    fake.stepping = true;
    aka_stream_t *stream = fake.task;
    if (!aka_stream_core_step(stream)) {
        fake.task = NULL;
        aka_stream_core_task_done(stream);
    }
    fake.stepping = false;
}

void aka_stream_port_sleep(uint32_t ms)
{
    fake.now += ms;
    produce();
}

void *aka_stream_port_mutex_new(void)
{
    static int mutex;
    return &mutex;
}

void aka_stream_port_mutex_delete(void *mutex)
{
    (void)mutex;
}
void aka_stream_port_lock(void *mutex)
{
    (void)mutex;
}
void aka_stream_port_unlock(void *mutex)
{
    (void)mutex;
}

bool aka_stream_port_start(aka_stream_t *stream)
{
    fake.task = stream;
    return true;
}

struct aka_net {
    connection_t *connection;
};

aka_stream_error_t aka_stream_net_open(const aka_url_t *url, aka_net_t **out)
{
    static struct aka_net nets[CONNECTIONS];
    TEST_ASSERT_TRUE(fake.opened < CONNECTIONS);
    connection_t *connection = &fake.connections[fake.opened];
    nets[fake.opened].connection = connection;
    connection->opened_at = fake.now;
    snprintf(connection->host, sizeof(connection->host), "%s", url->host);
    fake.opened++;
    if (connection->refuse != AKA_STREAM_NO_ERROR) {
        return connection->refuse;
    }
    fake.open_now++;
    *out = &nets[fake.opened - 1];
    return AKA_STREAM_NO_ERROR;
}

bool aka_stream_net_write(aka_net_t *net, const void *data, size_t len)
{
    snprintf(net->connection->request, sizeof(net->connection->request), "%.*s", (int)len,
             (const char *)data);
    return true;
}

int aka_stream_net_read(aka_net_t *net, void *data, size_t len, uint32_t timeout_ms)
{
    connection_t *connection = net->connection;
    size_t there = connection->len - connection->sent;
    if (there == 0) {
        if (connection->closes) {
            return AKA_NET_CLOSED;
        }
        fake.now += timeout_ms;
        return AKA_NET_WAIT;
    }
    there = there < len ? there : len;
    there = there < 1000 ? there : 1000;
    if (connection->trickle > 0) {
        if (fake.now + timeout_ms < connection->next_at) {
            fake.now += timeout_ms;
            return AKA_NET_WAIT;
        }
        // As select() would: back as soon as the bytes are there.
        fake.now = fake.now < connection->next_at ? connection->next_at : fake.now;
        connection->next_at = fake.now + 100;
        there = there < connection->trickle ? there : connection->trickle;
    }
    memcpy(data, connection->data + connection->sent, there);
    connection->sent += there;
    return (int)there;
}

void aka_stream_net_close(aka_net_t *net)
{
    fake.open_now -= net != NULL ? 1 : 0;
}

// ---------------- the replies ----------------

static uint8_t replies[CONNECTIONS][200000];

static size_t frames(uint8_t *at, int count, uint8_t first)
{
    for (int i = 0; i < count; i++) {
        uint8_t *frame = at + (size_t)i * MP3;
        memset(frame, (uint8_t)(first + i), MP3);
        frame[0] = 0xff;
        frame[1] = 0xfb;
        frame[2] = 0x90;
        frame[3] = 0x00;
    }
    return (size_t)count * MP3;
}

// Connection `n` answers with this head and then `count` frames.
static connection_t *reply(int n, const char *head, int count, bool closes)
{
    connection_t *connection = &fake.connections[n];
    const size_t at = strlen(head);
    memcpy(replies[n], head, at);
    connection->data = replies[n];
    connection->len = at + frames(replies[n] + at, count, 0);
    connection->closes = closes;
    return connection;
}

#define LIVE "ICY 200 OK\r\nicy-name:Test FM\r\nicy-br:128\r\ncontent-type:audio/mpeg\r\n\r\n"

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.now = 1000;
    aka_host_log_reset();
}

void tearDown(void)
{
    // A closed stream's task ends by itself, at its next step.
    for (int i = 0; i < 10; i++) {
        aka_stream_port_sleep(100);
    }
    TEST_ASSERT_EQUAL(0, fake.open_now);
    TEST_ASSERT_EQUAL(0, fake.allocations);
    TEST_ASSERT_NULL(fake.task);
}

static void on_closed(void *ctx, bool ran_out)
{
    (void)ctx;
    fake.closed_calls++;
    fake.ran_out = ran_out;
}

static aka_stream_t *open_stream(const char *url)
{
    aka_stream_t *stream = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_open(url, &stream));
    return stream;
}

// Reads until the source ends; returns the bytes.
static size_t drain(aka_src_t *src, uint8_t *to, size_t size)
{
    size_t total = 0;
    int got = 0;
    while ((got = src->read(src, to + total, size - total < 4096 ? size - total : 4096)) > 0) {
        total += (size_t)got;
    }
    TEST_ASSERT_EQUAL(0, got);
    return total;
}

static void run_for(uint32_t ms)
{
    for (const uint32_t until = fake.now + ms; fake.now < until;) {
        aka_stream_port_sleep(10);
    }
}

static uint8_t got[200000];

// ---------------- the tests ----------------

static void test_plays_frames_and_names_the_station(void)
{
    connection_t *connection = reply(0, LIVE, 40, false);
    aka_stream_t *stream = open_stream("http://radio.example:8000/live");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    TEST_ASSERT_TRUE(fake.now - 1000 >= AKA_STREAM_PREBUFFER_MS);
    TEST_ASSERT_TRUE(fake.now - 1000 < 2000);
    TEST_ASSERT_NOT_NULL(strstr(connection->request, "GET /live HTTP/1.1\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(connection->request, "Host: radio.example:8000\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(connection->request, "Icy-MetaData: 1\r\n"));
    aka_stream_info_t info;
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL_STRING("mp3", info.hint);
    TEST_ASSERT_EQUAL_STRING("Test FM", info.name);
    TEST_ASSERT_EQUAL(128, info.bitrate_kbps);
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, on_closed, NULL, &src));
    aka_src_t *second = NULL;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_stream_source(stream, NULL, NULL, &second));
    TEST_ASSERT_FALSE(src->seekable);
    TEST_ASSERT_EQUAL(AKA_SRC_SIZE_UNKNOWN, src->size(src));
    const uint32_t before = fake.now;
    const size_t total = drain(src, got, sizeof(got));
    TEST_ASSERT_EQUAL(40 * MP3, total);
    TEST_ASSERT_EQUAL(total, src->tell(src));
    // It waited about the underrun time, not longer.
    TEST_ASSERT_TRUE(fake.now - before < 2 * AKA_STREAM_UNDERRUN_MS + 200);
    src->close(src);
    TEST_ASSERT_EQUAL(1, fake.closed_calls);
    TEST_ASSERT_TRUE(fake.ran_out);
    aka_stream_close(stream);
}

static void test_title_comes_with_the_data(void)
{
    static const char head[] = "HTTP/1.0 200 OK\r\nicy-metaint:4170\r\n"
                               "content-type:audio/mpeg\r\n\r\n";
    connection_t *connection = &fake.connections[0];
    static const char block[] = "\x02StreamTitle='Song A';\0\0\0\0\0\0\0\0\0\0\0";
    size_t at = strlen(head);
    memcpy(replies[0], head, at);
    for (int i = 0; i < 4; i++) {
        at += frames(replies[0] + at, 10, 0);
        memcpy(replies[0] + at, block, 33);
        at += 33;
    }
    connection->data = replies[0];
    connection->len = at;
    aka_stream_t *stream = open_stream("http://h/s");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    aka_stream_info_t info;
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL_STRING("Song A", info.title);
    aka_stream_close(stream);
}

static void test_reconnects_with_backoff_and_goes_on(void)
{
    reply(0, LIVE, 20, true);
    fake.connections[1].refuse = AKA_STREAM_ERR_CONNECT;
    fake.connections[2].refuse = AKA_STREAM_ERR_CONNECT;
    reply(3, LIVE, 20, false);
    aka_stream_t *stream = open_stream("http://h/s");
    run_for(500); // the first attempt comes a second after the drop
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: reconnect n=1"));
    aka_stream_info_t info;
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL(1, info.reconnects);
    TEST_ASSERT_EQUAL(20 * MP3, info.buffered); // the buffer is kept
    run_for(8000);
    TEST_ASSERT_EQUAL(4, fake.opened);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "reconnect n=3"));
    const uint32_t first = fake.connections[1].opened_at - fake.connections[0].opened_at;
    const uint32_t second = fake.connections[2].opened_at - fake.connections[1].opened_at;
    const uint32_t third = fake.connections[3].opened_at - fake.connections[2].opened_at;
    TEST_ASSERT_UINT32_WITHIN(300, 1000, first);
    TEST_ASSERT_UINT32_WITHIN(200, 2000, second);
    TEST_ASSERT_UINT32_WITHIN(200, 4000, third);
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL(0, info.reconnects);
    TEST_ASSERT_EQUAL(40 * MP3, info.buffered);
    aka_stream_close(stream);
}

static void test_silence_is_a_drop(void)
{
    reply(0, LIVE, 20, false);
    reply(1, LIVE, 20, false);
    aka_stream_t *stream = open_stream("http://h/s");
    run_for(AKA_STREAM_STALL_MS - 1000);
    TEST_ASSERT_EQUAL(1, fake.opened);
    run_for(3000);
    TEST_ASSERT_EQUAL(2, fake.opened);
    aka_stream_close(stream);
}

static void test_first_failure_is_final(void)
{
    static const struct {
        aka_stream_error_t refuse;
        esp_err_t result;
    } CASES[] = {{AKA_STREAM_ERR_TLS, ESP_FAIL},
                 {AKA_STREAM_ERR_CONNECT, ESP_FAIL},
                 {AKA_STREAM_ERR_NO_MEMORY, ESP_ERR_NO_MEM}};
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        memset(&fake.connections, 0, sizeof(fake.connections));
        fake.opened = 0;
        fake.connections[0].refuse = CASES[i].refuse;
        aka_stream_t *stream = open_stream("https://h/s");
        TEST_ASSERT_EQUAL(CASES[i].result, aka_stream_wait(stream, 5000));
        aka_stream_info_t info;
        aka_stream_info(stream, &info);
        TEST_ASSERT_EQUAL(AKA_STREAM_FAILED, info.state);
        TEST_ASSERT_EQUAL(CASES[i].refuse, info.error);
        run_for(3000);
        TEST_ASSERT_EQUAL(1, fake.opened);
        aka_stream_close(stream);
    }
    TEST_ASSERT_EQUAL_STRING("tls error", aka_stream_error_text(AKA_STREAM_ERR_TLS));
}

static void test_not_audio(void)
{
    static const char page[] = "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n<html></html>";
    fake.connections[0].data = (const uint8_t *)page;
    fake.connections[0].len = strlen(page);
    fake.connections[0].closes = true;
    aka_stream_t *stream = open_stream("http://h/index.html");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, aka_stream_wait(stream, 5000));
    aka_stream_info_t info;
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL_STRING("unsupported", aka_stream_error_text(info.error));
    aka_stream_close(stream);
}

static void test_server_says_no(void)
{
    static const char no[] = "HTTP/1.1 404 Not Found\r\n\r\n";
    fake.connections[0].data = (const uint8_t *)no;
    fake.connections[0].len = strlen(no);
    aka_stream_t *stream = open_stream("http://h/gone");
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_stream_wait(stream, 5000));
    aka_stream_info_t info;
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL(AKA_STREAM_ERR_HTTP, info.error);
    TEST_ASSERT_EQUAL(404, info.http_status);
    aka_stream_close(stream);
}

static void test_follows_a_redirect_and_a_playlist(void)
{
    static const char moved[] = "HTTP/1.1 302 Found\r\nLocation: http://two/list.pls\r\n\r\n";
    static const char list[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/x-scpls\r\n\r\n"
                               "[playlist]\r\nFile1=http://three:8000/s\r\n";
    fake.connections[0].data = (const uint8_t *)moved;
    fake.connections[0].len = strlen(moved);
    fake.connections[1].data = (const uint8_t *)list;
    fake.connections[1].len = strlen(list);
    fake.connections[1].closes = true;
    reply(2, LIVE, 20, false);
    aka_stream_t *stream = open_stream("http://one/s");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    TEST_ASSERT_EQUAL(3, fake.opened);
    TEST_ASSERT_EQUAL_STRING("two", fake.connections[1].host);
    TEST_ASSERT_EQUAL_STRING("three", fake.connections[2].host);
    aka_stream_close(stream);
}

static void test_a_file_is_resumed_and_ends(void)
{
    static char head[160];
    const int count = 30;
    snprintf(head, sizeof(head),
             "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: %d\r\n\r\n",
             count * MP3);
    connection_t *connection = reply(0, head, count, true);
    connection->len -= 10 * MP3 + 100; // breaks off
    const size_t received = (size_t)(20 * MP3 - 100);
    static char resumed[160];
    snprintf(resumed, sizeof(resumed),
             "HTTP/1.1 206 Partial\r\nContent-Range: bytes %u-%d/%d\r\n\r\n", (unsigned)received,
             count * MP3 - 1, count * MP3);
    static uint8_t whole[30 * MP3];
    frames(whole, count, 0);
    memcpy(replies[1], resumed, strlen(resumed));
    memcpy(replies[1] + strlen(resumed), whole + received, sizeof(whole) - received);
    fake.connections[1].data = replies[1];
    fake.connections[1].len = strlen(resumed) + sizeof(whole) - received;
    fake.connections[1].closes = true;

    aka_stream_t *stream = open_stream("http://h/file.mp3");
    run_for(3000);
    char range[64];
    snprintf(range, sizeof(range), "Range: bytes=%u-\r\n", (unsigned)received);
    TEST_ASSERT_NOT_NULL(strstr(fake.connections[1].request, range));
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, NULL, NULL, &src));
    TEST_ASSERT_EQUAL(sizeof(whole), drain(src, got, sizeof(got)));
    TEST_ASSERT_EQUAL_MEMORY(whole, got, sizeof(whole));
    src->close(src);
    aka_stream_info_t info;
    aka_stream_info(stream, &info);
    TEST_ASSERT_EQUAL(AKA_STREAM_FINISHED, info.state);
    TEST_ASSERT_EQUAL(2, fake.opened);
    aka_stream_close(stream);
}

static void test_chunked_reply(void)
{
    static const char head[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n"
                               "Transfer-Encoding: chunked\r\n\r\n";
    static uint8_t body[5 * MP3];
    frames(body, 5, 0);
    size_t at = strlen(head);
    memcpy(replies[0], head, at);
    at += (size_t)sprintf((char *)replies[0] + at, "%x\r\n", (unsigned)sizeof(body));
    memcpy(replies[0] + at, body, sizeof(body));
    at += sizeof(body);
    memcpy(replies[0] + at, "\r\n0\r\n\r\n", 7);
    fake.connections[0].data = replies[0];
    fake.connections[0].len = at + 7;
    aka_stream_t *stream = open_stream("http://h/s");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, NULL, NULL, &src));
    TEST_ASSERT_EQUAL(sizeof(body), drain(src, got, sizeof(got)));
    TEST_ASSERT_EQUAL_MEMORY(body, got, sizeof(body));
    src->close(src);
    aka_stream_close(stream);
}

static void test_close_under_an_open_source(void)
{
    reply(0, LIVE, 20, false);
    aka_stream_t *stream = open_stream("http://h/s");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, on_closed, NULL, &src));
    aka_stream_close(stream);
    TEST_ASSERT_EQUAL(0, src->read(src, got, 100));
    src->close(src);
    TEST_ASSERT_FALSE(fake.ran_out);
}

static void test_the_simple_call(void)
{
    reply(0, LIVE, 200, false);
    aka_src_t *src = NULL;
    const char *hint = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_http_open("http://h/s", &src, &hint));
    TEST_ASSERT_EQUAL_STRING("mp3", hint);
    TEST_ASSERT_EQUAL(100, src->read(src, got, 100));
    src->close(src);
    run_for(100); // the task ends by itself and frees the rest
}

static void test_the_simple_call_fails_cleanly(void)
{
    fake.connections[0].refuse = AKA_STREAM_ERR_CONNECT;
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_src_http_open("http://h/s", &src, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_src_http_open("nonsense", &src, NULL));
}

// A decoder asks until its window is full: a trickle may not keep it for long.
static void test_a_trickle_does_not_hold_the_reader(void)
{
    connection_t *connection = reply(0, LIVE, 400, false);
    connection->len = strlen(LIVE) + 9000; // enough to start
    aka_stream_t *stream = open_stream("http://h/s");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, on_closed, NULL, &src));
    TEST_ASSERT_TRUE(src->read(src, got, sizeof(got)) > 0);
    connection->trickle = 100; // 1 kB/s: never silent long enough
    connection->len = strlen(LIVE) + 400 * MP3;
    const uint32_t before = fake.now;
    int count = 0;
    size_t total = 0;
    while ((count = src->read(src, got, 16 * 1024 - total % (16 * 1024))) > 0) {
        total += (size_t)count;
        TEST_ASSERT_TRUE(fake.now - before < 4 * AKA_STREAM_BLOCK_MS);
    }
    TEST_ASSERT_TRUE(fake.now - before >= AKA_STREAM_BLOCK_MS);
    TEST_ASSERT_TRUE(fake.now - before < 2 * AKA_STREAM_BLOCK_MS);
    src->close(src);
    TEST_ASSERT_TRUE(fake.ran_out);
    aka_stream_close(stream);
}

static void test_a_slow_station_is_not_cut(void)
{
    connection_t *connection = reply(0, LIVE, 400, false);
    connection->len = strlen(LIVE) + 9000;
    aka_stream_t *stream = open_stream("http://h/s");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, NULL, NULL, &src));
    TEST_ASSERT_TRUE(src->read(src, got, sizeof(got)) > 0);
    connection->trickle = 240; // about 16 kbit/s with the reader's waits
    connection->len = strlen(LIVE) + 400 * MP3;
    for (const uint32_t before = fake.now; fake.now - before < 30000;) {
        TEST_ASSERT_TRUE(src->read(src, got, 1024) > 0);
    }
    src->close(src);
    aka_stream_close(stream);
}

// A FLAC file cannot be taken up in the middle by a new decoder: after an
// underrun it comes again from its top, also when it had all arrived meanwhile.
static void test_a_flac_file_starts_over_after_an_underrun(void)
{
    static char head[160];
    static uint8_t whole[20000];
    memset(whole, 'a', sizeof(whole));
    memcpy(whole, "fLaC", 4);
    snprintf(head, sizeof(head),
             "HTTP/1.1 200 OK\r\nContent-Type: audio/flac\r\nContent-Length: %u\r\n\r\n",
             (unsigned)sizeof(whole));
    for (int n = 0; n < 2; n++) {
        const size_t at = strlen(head);
        memcpy(replies[n], head, at);
        memcpy(replies[n] + at, whole, sizeof(whole));
        fake.connections[n].data = replies[n];
        fake.connections[n].len = at + sizeof(whole);
        fake.connections[n].closes = true;
    }
    fake.connections[0].len -= 8000; // the rest is late
    fake.connections[0].closes = false;
    aka_stream_t *stream = open_stream("http://h/file.flac");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    aka_src_t *src = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, NULL, NULL, &src));
    const uint32_t before = fake.now;
    TEST_ASSERT_EQUAL(12000, drain(src, got, sizeof(got)));
    TEST_ASSERT_TRUE(fake.now - before >= AKA_STREAM_STARVE_MS);
    fake.connections[0].len += 8000; // all there while the player plays it out
    run_for(500);
    src->close(src);
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_wait(stream, 5000));
    TEST_ASSERT_EQUAL(2, fake.opened);
    TEST_ASSERT_NULL(strstr(fake.connections[1].request, "Range:"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_stream_source(stream, NULL, NULL, &src));
    TEST_ASSERT_EQUAL(sizeof(whole), drain(src, got, sizeof(got)));
    TEST_ASSERT_EQUAL_MEMORY(whole, got, sizeof(whole));
    src->close(src);
    aka_stream_close(stream);
}

static void test_close_does_not_wait_for_the_task(void)
{
    reply(0, LIVE, 20, false);
    aka_stream_t *stream = open_stream("http://h/s");
    const uint32_t before = fake.now;
    aka_stream_close(stream);
    TEST_ASSERT_EQUAL(before, fake.now);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_plays_frames_and_names_the_station);
    RUN_TEST(test_title_comes_with_the_data);
    RUN_TEST(test_reconnects_with_backoff_and_goes_on);
    RUN_TEST(test_silence_is_a_drop);
    RUN_TEST(test_first_failure_is_final);
    RUN_TEST(test_not_audio);
    RUN_TEST(test_server_says_no);
    RUN_TEST(test_follows_a_redirect_and_a_playlist);
    RUN_TEST(test_a_file_is_resumed_and_ends);
    RUN_TEST(test_chunked_reply);
    RUN_TEST(test_close_under_an_open_source);
    RUN_TEST(test_the_simple_call);
    RUN_TEST(test_the_simple_call_fails_cleanly);
    RUN_TEST(test_a_trickle_does_not_hold_the_reader);
    RUN_TEST(test_a_slow_station_is_not_cut);
    RUN_TEST(test_a_flac_file_starts_over_after_an_underrun);
    RUN_TEST(test_close_does_not_wait_for_the_task);
    return UNITY_END();
}
