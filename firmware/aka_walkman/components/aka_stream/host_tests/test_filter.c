// What reaches the decoder: whole MP3 and AAC frames, renumbered Ogg pages,
// boundaries between streams, and the buffer's marks.
#include <string.h>

#include "aka_stream_buffer.h"
#include "aka_stream_filter.h"
#include "unity.h"

static struct {
    uint8_t data[1 << 18];
    size_t len;
    int pieces;
    int boundaries;
    size_t boundary_at;
} out;

static aka_filter_t filter;

static void on_data(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    TEST_ASSERT_TRUE(out.len + len <= sizeof(out.data));
    memcpy(out.data + out.len, data, len);
    out.len += len;
    out.pieces++;
}

static void on_boundary(void *ctx)
{
    (void)ctx;
    out.boundaries++;
    out.boundary_at = out.len;
}

static const aka_stream_sink_t SINK = {.data = on_data, .boundary = on_boundary};

void setUp(void)
{
    memset(&out, 0, sizeof(out));
}

void tearDown(void) {}

// Feeds in pieces of an odd size, as the network would.
static void feed(const uint8_t *data, size_t len, size_t piece)
{
    for (size_t at = 0; at < len; at += piece) {
        aka_filter_feed(&filter, data + at, len - at < piece ? len - at : piece, &SINK);
    }
}

// ---------------- MP3 and AAC ----------------

#define MP3_44 417 // 128 kbit/s at 44.1 kHz
#define MP3_48 384 // and at 48 kHz

static size_t mp3(uint8_t *at, bool at_48k, uint8_t fill)
{
    const size_t bytes = at_48k ? MP3_48 : MP3_44;
    memset(at, fill, bytes);
    at[0] = 0xff;
    at[1] = 0xfb;
    at[2] = at_48k ? 0x94 : 0x90;
    at[3] = 0x00;
    return bytes;
}

static size_t adts(uint8_t *at, size_t bytes, uint8_t fill)
{
    memset(at, fill, bytes);
    at[0] = 0xff;
    at[1] = 0xf1;
    at[2] = 0x50; // AAC-LC, 44.1 kHz
    at[3] = (uint8_t)(0x80 | (bytes >> 11));
    at[4] = (uint8_t)(bytes >> 3);
    at[5] = (uint8_t)(((bytes & 7) << 5) | 0x1f);
    at[6] = 0xfc;
    return bytes;
}

static void test_mp3_from_the_middle_of_a_frame(void)
{
    static uint8_t stream[8000];
    size_t len = 0;
    len += mp3(stream, false, 0x11);
    memmove(stream, stream + 100, len - 100); // the tail of a frame
    len -= 100;
    const size_t first = len;
    for (int i = 0; i < 5; i++) {
        len += mp3(stream + len, false, (uint8_t)(0x20 + i));
    }
    len += mp3(stream + len, false, 0x55) - 200; // and a cut one
    TEST_ASSERT_TRUE(aka_filter_start(&filter, "audio/mpeg"));
    feed(stream, len, 333);
    TEST_ASSERT_EQUAL(5 * MP3_44, out.len);
    TEST_ASSERT_EQUAL_MEMORY(stream + first, out.data, out.len);
    TEST_ASSERT_EQUAL_STRING("mp3", aka_filter_hint(&filter));
    TEST_ASSERT_TRUE(aka_filter_resumable(&filter));
    TEST_ASSERT_EQUAL(0, out.boundaries);
}

static void test_reconnect_drops_the_half_frame(void)
{
    static uint8_t stream[4000];
    size_t len = 0;
    for (int i = 0; i < 4; i++) {
        len += mp3(stream + len, false, (uint8_t)i);
    }
    aka_filter_start(&filter, "audio/mpeg");
    feed(stream, 3 * MP3_44 + 100, 4096);
    aka_filter_restart(&filter, &SINK);
    feed(stream + 100, len - 100, 4096); // the new connection starts anywhere
    TEST_ASSERT_EQUAL(6 * MP3_44, out.len);
    TEST_ASSERT_EQUAL_MEMORY(stream + MP3_44, out.data + 3 * MP3_44, 3 * MP3_44);
    TEST_ASSERT_EQUAL(0, out.boundaries);
}

static void test_another_rate_is_a_boundary(void)
{
    static uint8_t stream[8000];
    size_t len = 0;
    for (int i = 0; i < 3; i++) {
        len += mp3(stream + len, false, 1);
    }
    for (int i = 0; i < 3; i++) {
        len += mp3(stream + len, true, 2);
    }
    aka_filter_start(&filter, NULL);
    feed(stream, len, 100);
    TEST_ASSERT_EQUAL(len, out.len);
    TEST_ASSERT_EQUAL(1, out.boundaries);
    TEST_ASSERT_EQUAL(3 * MP3_44, out.boundary_at);
}

static void test_aac_labelled_as_mpeg(void)
{
    static uint8_t stream[8000];
    size_t len = 0;
    for (size_t i = 0; i < 4; i++) {
        len += adts(stream + len, 300 + i * 7, 0x42);
    }
    aka_filter_start(&filter, "audio/mpeg");
    feed(stream, len, 11);
    TEST_ASSERT_EQUAL(len, out.len);
    TEST_ASSERT_EQUAL_STRING("aac", aka_filter_hint(&filter));
}

static void test_id3_tag_is_passed_over(void)
{
    static uint8_t stream[80000];
    // A tag of 70000 bytes, a cover say: more than the search limit.
    const uint8_t tag[10] = {'I', 'D', '3', 4, 0, 0, 0, 4, 0x22, 0x70};
    memcpy(stream, tag, sizeof(tag));
    memset(stream + 10, 0xff, 70000);
    size_t len = 70010;
    len += mp3(stream + len, false, 3);
    len += mp3(stream + len, false, 4);
    aka_filter_start(&filter, "audio/mpeg");
    feed(stream, len, 4096);
    TEST_ASSERT_FALSE(filter.failed);
    TEST_ASSERT_EQUAL(2 * MP3_44, out.len);
}

static void test_not_audio(void)
{
    static uint8_t junk[70000];
    memset(junk, 'x', sizeof(junk));
    TEST_ASSERT_FALSE(aka_filter_start(&filter, "text/html"));
    TEST_ASSERT_FALSE(aka_filter_start(&filter, "audio/mp4"));
    TEST_ASSERT_TRUE(aka_filter_start(&filter, "application/octet-stream"));
    feed(junk, sizeof(junk), 4096);
    TEST_ASSERT_TRUE(filter.failed);
    TEST_ASSERT_EQUAL(0, out.len);
}

static void test_flac_passes_and_is_a_new_stream_after_a_break(void)
{
    static const uint8_t flac[] = "fLaC and then whatever the file holds";
    aka_filter_start(&filter, "audio/flac");
    feed(flac, sizeof(flac), 5);
    TEST_ASSERT_EQUAL(sizeof(flac), out.len);
    TEST_ASSERT_EQUAL_MEMORY(flac, out.data, out.len);
    TEST_ASSERT_EQUAL_STRING("flac", aka_filter_hint(&filter));
    TEST_ASSERT_FALSE(aka_filter_resumable(&filter));
    aka_filter_restart(&filter, &SINK);
    TEST_ASSERT_EQUAL(1, out.boundaries);
    feed(flac, sizeof(flac), 4096);
    TEST_ASSERT_EQUAL(2 * sizeof(flac), out.len);
    TEST_ASSERT_FALSE(filter.failed);
}

// ---------------- Ogg ----------------

static uint32_t crc(const uint8_t *data, size_t len)
{
    uint32_t value = 0;
    for (size_t i = 0; i < len; i++) {
        value ^= (uint32_t)data[i] << 24;
        for (int bit = 0; bit < 8; bit++) {
            value = value & 0x80000000u ? (value << 1) ^ 0x04c11db7u : value << 1;
        }
    }
    return value;
}

static void le32(uint8_t *at, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        at[i] = (uint8_t)(value >> (8 * i));
    }
}

static uint32_t read_le32(const uint8_t *at)
{
    return at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

#define PAGE 58 // 27 + 1 + 30

static size_t page(uint8_t *at, uint8_t flags, uint32_t serial, uint32_t sequence, uint8_t fill)
{
    memset(at, 0, PAGE);
    memcpy(at, "OggS", 4);
    at[5] = flags;
    le32(at + 14, serial);
    le32(at + 18, sequence);
    at[26] = 1;
    at[27] = 30;
    memset(at + 28, fill, 30);
    le32(at + 22, crc(at, PAGE));
    return PAGE;
}

// Page `n` of what came out has this number and fill, and a right checksum.
static void assert_page(size_t n, uint32_t sequence, uint8_t fill)
{
    uint8_t copy[PAGE];
    memcpy(copy, out.data + n * PAGE, PAGE);
    TEST_ASSERT_EQUAL(sequence, read_le32(copy + 18));
    TEST_ASSERT_EQUAL(fill, copy[28]);
    const uint32_t stated = read_le32(copy + 22);
    le32(copy + 22, 0);
    TEST_ASSERT_EQUAL_UINT32(crc(copy, PAGE), stated);
}

static void test_ogg_joined_in_the_middle(void)
{
    static uint8_t stream[1024];
    size_t len = 0;
    len += page(stream + len, 2, 7, 0, 1);    // the start
    len += page(stream + len, 0, 7, 1, 2);    // comments and setup
    len += page(stream + len, 1, 7, 900, 3);  // goes on with a packet we never saw
    len += page(stream + len, 1, 7, 901, 4);  // and so does this one
    len += page(stream + len, 0, 7, 902, 5);
    len += page(stream + len, 1, 7, 903, 6);  // goes on with one we have
    aka_filter_start(&filter, "application/ogg");
    feed(stream, len, 13);
    TEST_ASSERT_EQUAL(4 * PAGE, out.len);
    assert_page(0, 0, 1);
    assert_page(1, 1, 2);
    assert_page(2, 2, 5);
    assert_page(3, 3, 6);
    TEST_ASSERT_EQUAL(0, out.boundaries);
    TEST_ASSERT_EQUAL_STRING("ogg", aka_filter_hint(&filter));
}

static void test_ogg_chain_and_damage(void)
{
    static uint8_t stream[1024];
    size_t len = 0;
    len += page(stream + len, 2, 7, 0, 1);
    len += page(stream + len, 0, 7, 1, 2);
    stream[len - 1] ^= 0xff; // damaged: dropped
    memcpy(stream + len, "junk", 4);
    len += 4;
    len += page(stream + len, 0, 7, 2, 3);
    len += page(stream + len, 2, 8, 0, 4); // the next song
    len += page(stream + len, 0, 8, 1, 5);
    aka_filter_start(&filter, "audio/ogg");
    feed(stream, len, 4096);
    TEST_ASSERT_EQUAL(4 * PAGE, out.len);
    assert_page(0, 0, 1);
    assert_page(1, 1, 3);
    assert_page(2, 0, 4);
    assert_page(3, 1, 5);
    TEST_ASSERT_EQUAL(1, out.boundaries);
    TEST_ASSERT_EQUAL(2 * PAGE, out.boundary_at);
    // A new connection starts the streams anew.
    aka_filter_restart(&filter, &SINK);
    feed(stream, PAGE, 4096);
    TEST_ASSERT_EQUAL(2, out.boundaries);
}

// ---------------- the buffer ----------------

static void test_buffer_wraps_and_stops_at_bounds(void)
{
    static uint8_t memory[16];
    static aka_buffer_t buffer;
    aka_buffer_init(&buffer, memory, sizeof(memory));
    uint8_t data[20];
    TEST_ASSERT_EQUAL(10, aka_buffer_write(&buffer, (const uint8_t *)"0123456789", 10));
    TEST_ASSERT_EQUAL(8, aka_buffer_read(&buffer, data, 8));
    aka_buffer_bound(&buffer);
    aka_buffer_bound(&buffer); // twice in one place
    TEST_ASSERT_EQUAL(14, aka_buffer_write(&buffer, (const uint8_t *)"abcdefghijklmnop", 16));
    TEST_ASSERT_EQUAL(2, aka_buffer_read(&buffer, data, sizeof(data)));
    TEST_ASSERT_TRUE(aka_buffer_at_bound(&buffer));
    TEST_ASSERT_EQUAL(0, aka_buffer_read(&buffer, data, sizeof(data)));
    aka_buffer_pass_bound(&buffer);
    TEST_ASSERT_EQUAL(14, aka_buffer_read(&buffer, data, sizeof(data)));
    TEST_ASSERT_EQUAL_MEMORY("abcdefghijklmn", data, 14);
    TEST_ASSERT_EQUAL(0, aka_buffer_used(&buffer));
}

static void test_title_follows_what_is_read(void)
{
    static uint8_t memory[64];
    static aka_buffer_t buffer;
    aka_buffer_init(&buffer, memory, sizeof(memory));
    aka_buffer_title(&buffer, "one"); // the first is there at once
    TEST_ASSERT_EQUAL_STRING("one", aka_buffer_current_title(&buffer));
    uint8_t data[64];
    aka_buffer_write(&buffer, memory, 10);
    aka_buffer_title(&buffer, "two");
    aka_buffer_write(&buffer, memory, 10);
    TEST_ASSERT_EQUAL_STRING("one", aka_buffer_current_title(&buffer));
    aka_buffer_read(&buffer, data, 9);
    TEST_ASSERT_EQUAL_STRING("one", aka_buffer_current_title(&buffer));
    aka_buffer_read(&buffer, data, 1);
    TEST_ASSERT_EQUAL_STRING("two", aka_buffer_current_title(&buffer));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mp3_from_the_middle_of_a_frame);
    RUN_TEST(test_reconnect_drops_the_half_frame);
    RUN_TEST(test_another_rate_is_a_boundary);
    RUN_TEST(test_aac_labelled_as_mpeg);
    RUN_TEST(test_id3_tag_is_passed_over);
    RUN_TEST(test_not_audio);
    RUN_TEST(test_flac_passes_and_is_a_new_stream_after_a_break);
    RUN_TEST(test_ogg_joined_in_the_middle);
    RUN_TEST(test_ogg_chain_and_damage);
    RUN_TEST(test_buffer_wraps_and_stops_at_bounds);
    RUN_TEST(test_title_follows_what_is_read);
    return UNITY_END();
}
