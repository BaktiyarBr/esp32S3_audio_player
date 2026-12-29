// The audio file as a source, over a made-up file that is encrypted with a
// made-up key. The fetch task is played by the wait function.
#include <stdlib.h>
#include <string.h>

#include "aka_sp_audio.h"
#include "aka_sp_crypto.h"
#include "unity.h"

#define SIZE (3 * AKA_SP_CHUNKS * AKA_SP_CHUNK_BYTES / 2 + 1234) // more than the cache
#define STREAM (SIZE - AKA_SP_OGG_AT)

static const uint8_t KEY[16] = {1, 2, 3, 4, 5, 6, 7, 8};
static uint8_t plain[SIZE];
static uint8_t sealed[SIZE];

static struct {
    aka_sp_audio_t *audio;
    uint32_t now;
    bool fetching;  // the fetch task runs
    unsigned fails; // the next fetches that fail
    unsigned fetches;
    int closed;
    bool ended;
    bool starved;
    int freed;
    int locked;
} fake;

static esp_err_t fetch(void *ctx, uint64_t offset, uint8_t *out, size_t len, size_t *got,
                       uint64_t *total)
{
    (void)ctx;
    TEST_ASSERT_EQUAL(0, fake.locked); // never while others wait for it
    fake.fetches++;
    if (fake.fails > 0) {
        fake.fails--;
        return ESP_FAIL;
    }
    TEST_ASSERT_LESS_THAN(SIZE, offset);
    *got = len < SIZE - offset ? len : (size_t)(SIZE - offset);
    *total = SIZE;
    memcpy(out, sealed + offset, *got);
    return ESP_OK;
}

static void wait_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    fake.now += ms;
    static bool stepping; // a failed fetch waits too
    if (fake.fetching && !stepping) {
        stepping = true;
        (void)aka_sp_audio_step(fake.audio);
        stepping = false;
    }
}

static uint32_t now_ms(void *ctx)
{
    (void)ctx;
    return fake.now;
}
static void lock(void *ctx)
{
    (void)ctx;
    TEST_ASSERT_EQUAL(0, fake.locked++);
}
static void unlock(void *ctx)
{
    (void)ctx;
    fake.locked--;
}

static void closed(void *ctx, bool ended, bool starved)
{
    (void)ctx;
    fake.closed++;
    fake.ended = ended;
    fake.starved = starved;
}

static void freed(void *ctx)
{
    (void)ctx;
    fake.freed++;
}

static aka_sp_audio_t *make(const uint8_t key[16])
{
    const aka_sp_audio_io_t io = {.fetch = fetch,
                                  .wait = wait_ms,
                                  .now_ms = now_ms,
                                  .lock = lock,
                                  .unlock = unlock,
                                  .closed = closed,
                                  .freed = freed};
    fake.audio = aka_sp_audio_new(&io, key);
    TEST_ASSERT_NOT_NULL(fake.audio);
    fake.fetching = true;
    return fake.audio;
}

// The source's close, then the fetcher lets go.
static void done(aka_sp_audio_t *audio)
{
    aka_src_t *src = aka_sp_audio_src(audio);
    src->close(src);
    TEST_ASSERT_EQUAL(1, fake.closed);
    TEST_ASSERT_TRUE(aka_sp_audio_stopped(audio));
    TEST_ASSERT_EQUAL(0, fake.freed);
    aka_sp_audio_release(audio);
    TEST_ASSERT_EQUAL(1, fake.freed);
}

static void expect(aka_src_t *src, uint64_t at, size_t len, size_t piece)
{
    static uint8_t buffer[100000];
    while (len > 0) {
        const size_t want = piece < len ? piece : len;
        const int got = src->read(src, buffer, want);
        TEST_ASSERT_GREATER_THAN(0, got);
        TEST_ASSERT_EQUAL_MEMORY(plain + AKA_SP_OGG_AT + at, buffer, (size_t)got);
        at += (size_t)got;
        len -= (size_t)got;
        (void)aka_sp_audio_step(fake.audio); // the fetcher runs along
    }
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
}

void tearDown(void) {}

static void test_the_whole_file_comes_out_decrypted_without_its_header(void)
{
    aka_sp_audio_t *audio = make(KEY);
    TEST_ASSERT_EQUAL(ESP_OK, aka_sp_audio_ready(audio, 1000));
    aka_src_t *src = aka_sp_audio_src(audio);
    TEST_ASSERT_TRUE(src->seekable);
    TEST_ASSERT_EQUAL_INT64(STREAM, src->size(src));
    expect(src, 0, STREAM, 4099);
    uint8_t byte;
    TEST_ASSERT_EQUAL(0, src->read(src, &byte, 1));
    TEST_ASSERT_EQUAL_UINT64(STREAM, src->tell(src));
    done(audio);
    TEST_ASSERT_TRUE(fake.ended);
    TEST_ASSERT_FALSE(fake.starved);
}

static void test_it_can_seek_back_and_forth(void)
{
    aka_sp_audio_t *audio = make(KEY);
    TEST_ASSERT_EQUAL(ESP_OK, aka_sp_audio_ready(audio, 1000));
    aka_src_t *src = aka_sp_audio_src(audio);
    static const uint64_t AT[] = {0, STREAM - 100, 70000, STREAM / 2, 1, 1000000, 0};
    for (size_t i = 0; i < sizeof(AT) / sizeof(AT[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, AT[i]));
        TEST_ASSERT_EQUAL_UINT64(AT[i], src->tell(src));
        expect(src, AT[i], 100, 33);
    }
    TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, STREAM));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, src->seek(src, STREAM + 1));
    done(audio);
}

static void test_a_wrong_key_is_found_at_the_start(void)
{
    static const uint8_t OTHER[16] = {9};
    aka_sp_audio_t *audio = make(OTHER);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, aka_sp_audio_ready(audio, 1000));
    done(audio);
}

static void test_a_download_that_fails_is_given_up(void)
{
    aka_sp_audio_t *audio = make(KEY);
    fake.fails = 1000;
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_sp_audio_ready(audio, 60000));
    TEST_ASSERT_EQUAL(5, fake.fetches);
    uint8_t byte;
    TEST_ASSERT_EQUAL(-1, aka_sp_audio_src(audio)->read(aka_sp_audio_src(audio), &byte, 1));
    done(audio);
    TEST_ASSERT_TRUE(fake.starved);
}

static void test_a_few_failures_are_tried_again(void)
{
    aka_sp_audio_t *audio = make(KEY);
    fake.fails = 3;
    TEST_ASSERT_EQUAL(ESP_OK, aka_sp_audio_ready(audio, 60000));
    done(audio);
}

static void test_nothing_from_the_network_ends_a_read_in_time(void)
{
    aka_sp_audio_t *audio = make(KEY);
    TEST_ASSERT_EQUAL(ESP_OK, aka_sp_audio_ready(audio, 1000));
    aka_src_t *src = aka_sp_audio_src(audio);
    fake.fetching = false;
    TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, 5 * AKA_SP_CHUNK_BYTES));
    const uint32_t since = fake.now;
    uint8_t byte;
    TEST_ASSERT_EQUAL(0, src->read(src, &byte, 1));
    TEST_ASSERT_UINT32_WITHIN(100, AKA_SP_STARVE_MS, fake.now - since);
    done(audio);
    TEST_ASSERT_TRUE(fake.starved);
    TEST_ASSERT_FALSE(fake.ended);
}

int main(void)
{
    for (size_t i = 0; i < SIZE; i++) {
        plain[i] = (uint8_t)(i * 31 + (i >> 11));
    }
    memcpy(plain + AKA_SP_OGG_AT, "OggS", 4);
    memcpy(sealed, plain, SIZE);
    static const uint8_t IV[16] = {0x72, 0xe0, 0x67, 0xfb, 0xdd, 0xcb, 0xcf, 0x77,
                                   0xeb, 0xe8, 0xbc, 0x64, 0x3f, 0x63, 0x0d, 0x93};
    if (!aka_sp_aes128_ctr(KEY, IV, sealed, SIZE)) {
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_the_whole_file_comes_out_decrypted_without_its_header);
    RUN_TEST(test_it_can_seek_back_and_forth);
    RUN_TEST(test_a_wrong_key_is_found_at_the_start);
    RUN_TEST(test_a_download_that_fails_is_given_up);
    RUN_TEST(test_a_few_failures_are_tried_again);
    RUN_TEST(test_nothing_from_the_network_ends_a_read_in_time);
    return UNITY_END();
}
