// Matroska as other muxers write it: lacing, stripped headers, block groups,
// more than one track. The audio is Opus, whose silent packets can be made by
// hand: the frames that come out count the packets that were found.
#include <stdlib.h>

#include "vectors_signal.h"

#define PACKET_FRAMES 960
#define TOC_20_MS 0xfc // CELT, full band, stereo
// As a first byte this is no Opus packet, so that unlacing at the wrong place
// shows as an error.
#define FILLER 0xff
#define LACING_NONE 0x00
#define LACING_XIPH 0x02
#define LACING_FIXED 0x04
#define LACING_EBML 0x06

static uint8_t file[64 * 1024];
static size_t length;
// Where the audio has got to: blocks say when their first packet is due.
static unsigned audio_track;
static unsigned due_ms;
static unsigned cluster_ms;

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT(0, heap_blocks);
}

static void put(const void *data, size_t len)
{
    memcpy(file + length, data, len);
    length += len;
}

static void put_byte(unsigned byte)
{
    file[length++] = (uint8_t)byte;
}

// Starts an element with a size of four bytes, filled in by close_element().
static size_t open_element(uint32_t id)
{
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (id >> shift != 0) {
            put_byte(id >> shift);
        }
    }
    put_byte(0x10);
    put("\0\0\0", 3);
    return length;
}

static void close_element(size_t body)
{
    const size_t size = length - body;
    file[body - 4] = (uint8_t)(0x10 | size >> 24);
    file[body - 3] = (uint8_t)(size >> 16);
    file[body - 2] = (uint8_t)(size >> 8);
    file[body - 1] = (uint8_t)size;
}

static void element(uint32_t id, const void *data, size_t len)
{
    const size_t body = open_element(id);
    put(data, len);
    close_element(body);
}

static void number_element(uint32_t id, unsigned value)
{
    const uint8_t byte = (uint8_t)value;
    element(id, &byte, 1);
}

typedef struct {
    const char *codec;  // of the audio track
    int algorithm;      // of a content compression, or -1
    bool encrypted;
    bool video_first;   // another track in front
} tracks_t;

static const tracks_t plain = {.codec = "A_OPUS", .algorithm = -1};

static void track(unsigned number, unsigned type, const char *codec, const tracks_t *options)
{
    static const uint8_t head[19] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2,
                                     0,   0,   0x80, 0xbb, 0,  0,   0,   0,   0};
    const size_t entry = open_element(0xae);
    number_element(0xd7, number);
    number_element(0x83, type);
    element(0x86, codec, strlen(codec));
    element(0x63a2, head, sizeof(head));
    if (options != NULL && (options->algorithm >= 0 || options->encrypted)) {
        const size_t encodings = open_element(0x6d80);
        const size_t encoding = open_element(0x6240);
        if (options->encrypted) {
            element(0x5035, "", 0);
        } else {
            const size_t compression = open_element(0x5034);
            number_element(0x4254, (unsigned)options->algorithm);
            number_element(0x4255, TOC_20_MS); // the byte cut from every frame
            close_element(compression);
        }
        close_element(encoding);
        close_element(encodings);
    }
    close_element(entry);
}

// The EBML header, a segment and its tracks. Returns the open segment.
static size_t start(const tracks_t *options)
{
    length = 0;
    due_ms = 0;
    audio_track = options->video_first ? 3 : 1;
    const size_t header = open_element(0x1a45dfa3);
    element(0x4282, "matroska", 8);
    close_element(header);
    const size_t segment = open_element(0x18538067);
    element(0x114d9b74, "seek head", 9);
    const size_t tracks = open_element(0x1654ae6b);
    if (options->video_first) {
        track(1, 1, "V_VP9", NULL);
        track(2, 2, "A_AC3", NULL);
        track(3, 2, options->codec, options);
    } else {
        track(1, 2, options->codec, options);
    }
    close_element(tracks);
    return segment;
}

static size_t cluster(unsigned time)
{
    const size_t body = open_element(0x1f43b675);
    const uint8_t stamp[2] = {(uint8_t)(time >> 8), (uint8_t)time};
    element(0xe7, stamp, sizeof(stamp));
    cluster_ms = time;
    return body;
}

static void packet_bytes(size_t size)
{
    put_byte(TOC_20_MS);
    for (size_t i = 1; i < size; i++) {
        put_byte(FILLER);
    }
}

// The body of a block with `count` packets of `sizes`, laced as asked.
static void block_body(unsigned number, unsigned lacing, unsigned count, const size_t *sizes,
                       bool stripped)
{
    // A stripped packet lacks its first byte, and its listed size is without it.
    put_byte(0x80 | number);
    const unsigned time = due_ms - cluster_ms; // relative to the cluster
    put_byte(time >> 8);
    put_byte(time & 0xff);
    due_ms += number == audio_track ? 20 * count : 0;
    put_byte(0x80 | lacing);
    if (lacing != LACING_NONE) {
        put_byte(count - 1);
    }
    for (unsigned i = 0; lacing == LACING_XIPH && i + 1 < count; i++) {
        size_t left = sizes[i];
        while (left >= 255) {
            put_byte(255);
            left -= 255;
        }
        put_byte(left);
    }
    for (unsigned i = 0; lacing == LACING_EBML && i + 1 < count; i++) {
        // Two bytes each: the first size, then signed differences.
        const int value = i == 0 ? (int)sizes[0] : (int)sizes[i] - (int)sizes[i - 1] + 8191;
        put_byte(0x40 | value >> 8);
        put_byte(value & 0xff);
    }
    for (unsigned i = 0; i < count; i++) {
        if (stripped) {
            for (size_t n = 0; n < sizes[i]; n++) {
                put_byte(FILLER);
            }
        } else {
            packet_bytes(sizes[i]);
        }
    }
}

static void simple_block(unsigned number, unsigned lacing, unsigned count, const size_t *sizes)
{
    const size_t body = open_element(0xa3);
    block_body(number, lacing, count, sizes, false);
    close_element(body);
}

static size_t frames_of(esp_err_t expected, bool seekable)
{
    aka_codec_t *codec = NULL;
    esp_err_t err = aka_codec_open_src(memory(file, length, seekable), "mka", &codec);
    size_t frames = 0;
    if (err == ESP_OK) {
        frames = drain(codec, out, 1000, &err);
        aka_codec_close(codec);
    }
    TEST_ASSERT_EQUAL_INT(expected, err);
    return frames;
}

static void test_every_kind_of_lacing(void)
{
    static const size_t sizes[] = {300, 12, 700, 1, 90};
    static const size_t even[] = {40, 40, 40, 40};
    const size_t segment = start(&plain);
    const size_t body = cluster(0);
    simple_block(1, LACING_XIPH, 5, sizes);
    simple_block(1, LACING_EBML, 5, sizes);
    simple_block(1, LACING_FIXED, 4, even);
    simple_block(1, LACING_NONE, 1, sizes);
    close_element(body);
    close_element(segment);
    TEST_ASSERT_EQUAL_UINT(15 * PACKET_FRAMES, frames_of(ESP_OK, true));
    TEST_ASSERT_EQUAL_UINT(15 * PACKET_FRAMES, frames_of(ESP_OK, false));
}

static void test_lacing_that_does_not_fit_is_damage(void)
{
    static const size_t sizes[] = {20, 20};
    const size_t segment = start(&plain);
    const size_t body = cluster(0);
    const size_t block = open_element(0xa3);
    block_body(1, LACING_XIPH, 2, sizes, false);
    close_element(block);
    close_element(body);
    close_element(segment);
    file[length - 41] = 254; // the first packet, longer than what is there
    TEST_ASSERT_EQUAL_UINT(0, frames_of(ESP_FAIL, true));
}

static void test_the_audio_track_is_picked_and_the_others_passed_over(void)
{
    static const size_t sizes[] = {50};
    static const size_t video[] = {4000};
    tracks_t options = plain;
    options.video_first = true;
    const size_t segment = start(&options);
    const size_t body = cluster(0);
    simple_block(1, LACING_NONE, 1, video);
    simple_block(3, LACING_NONE, 1, sizes);
    simple_block(2, LACING_NONE, 1, video);
    simple_block(3, LACING_NONE, 1, sizes);
    close_element(body);
    element(0x1c53bb6b, "cues", 4);
    close_element(segment);
    TEST_ASSERT_EQUAL_UINT(2 * PACKET_FRAMES, frames_of(ESP_OK, true));
}

static void test_stripped_headers_are_put_back(void)
{
    tracks_t options = plain;
    options.algorithm = 3;
    const size_t segment = start(&options);
    const size_t body = cluster(0);
    const size_t block = open_element(0xa3);
    block_body(1, LACING_XIPH, 2, (const size_t[]){49, 59}, true);
    close_element(block);
    close_element(body);
    close_element(segment);
    TEST_ASSERT_EQUAL_UINT(2 * PACKET_FRAMES, frames_of(ESP_OK, true));
}

static void test_what_cannot_be_read_is_unsupported(void)
{
    tracks_t compressed = plain;
    compressed.algorithm = 0; // zlib
    tracks_t encrypted = plain;
    encrypted.encrypted = true;
    tracks_t other = plain;
    other.codec = "A_AAC";
    const tracks_t *cases[] = {&compressed, &encrypted, &other};
    for (size_t c = 0; c < 3; c++) {
        const size_t segment = start(cases[c]);
        close_element(cluster(0));
        close_element(segment);
        TEST_ASSERT_EQUAL_UINT(0, frames_of(ESP_ERR_NOT_SUPPORTED, true));
    }
}

static void test_a_block_group_says_what_is_padding(void)
{
    static const size_t sizes[] = {30};
    static const uint8_t ten_ms[] = {0x00, 0x98, 0x96, 0x80}; // in nanoseconds
    const size_t segment = start(&plain);
    const size_t body = cluster(0);
    simple_block(1, LACING_NONE, 1, sizes);
    const size_t group = open_element(0xa0);
    const size_t block = open_element(0xa1);
    block_body(1, LACING_NONE, 1, sizes, false);
    close_element(block);
    element(0x75a2, ten_ms, sizeof(ten_ms));
    close_element(group);
    close_element(body);
    close_element(segment);
    TEST_ASSERT_EQUAL_UINT(2 * PACKET_FRAMES - 480, frames_of(ESP_OK, true));
}

static void test_padding_of_another_track_is_not_taken_from_ours(void)
{
    static const size_t sizes[] = {30};
    static const uint8_t ten_ms[] = {0x00, 0x98, 0x96, 0x80};
    tracks_t options = plain;
    options.video_first = true;
    const size_t segment = start(&options);
    const size_t body = cluster(0);
    simple_block(3, LACING_NONE, 1, sizes);
    const size_t group = open_element(0xa0);
    const size_t block = open_element(0xa1);
    block_body(2, LACING_NONE, 1, sizes, false);
    close_element(block);
    element(0x75a2, ten_ms, sizeof(ten_ms));
    close_element(group);
    simple_block(3, LACING_NONE, 1, sizes);
    close_element(body);
    close_element(segment);
    TEST_ASSERT_EQUAL_UINT(2 * PACKET_FRAMES, frames_of(ESP_OK, true));
}

// Padding in the middle, as two joined files have it, with timestamps that
// leave the dropped frames out or count them.
static void test_padding_in_the_middle(void)
{
    static const size_t sizes[] = {30};
    static const uint8_t ten_ms[] = {0x00, 0x98, 0x96, 0x80};
    // A block missing as well: none, a later one, or the one right behind.
    static const unsigned missing[] = {0, 20, 4};
    for (unsigned variant = 0; variant < 6; variant++) {
        const unsigned left_out = variant % 2;
        const unsigned lost = missing[variant / 2];
        const size_t segment = start(&plain);
        size_t body = 0;
        for (unsigned c = 0; c < 40; c++) {
            body = cluster(due_ms);
            if (c == 3) {
                const size_t group = open_element(0xa0);
                const size_t block = open_element(0xa1);
                block_body(1, LACING_NONE, 1, sizes, false);
                close_element(block);
                element(0x75a2, ten_ms, sizeof(ten_ms));
                close_element(group);
                due_ms -= left_out ? 10 : 0;
            } else if (lost != 0 && c == lost) {
                due_ms += 20;
            } else {
                simple_block(1, LACING_NONE, 1, sizes);
            }
            close_element(body);
        }
        close_element(segment);
        if (lost) {
            frames_of(ESP_FAIL, true);
            continue;
        }
        const size_t all = 40 * PACKET_FRAMES - 480;
        TEST_ASSERT_EQUAL_UINT(all, frames_of(ESP_OK, true));
        // A seek from behind the padding says what the timestamps say.
        const uint64_t end = all + (left_out ? 0 : 480);
        aka_codec_t *codec = NULL;
        TEST_ASSERT_EQUAL_INT(ESP_OK,
                              aka_codec_open_src(memory(file, length, true), "mka", &codec));
        const uint64_t targets[] = {35 * PACKET_FRAMES, 100, 2 * PACKET_FRAMES};
        for (size_t t = 0; t < 3; t++) {
            uint64_t got = 0;
            TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[t], &got));
            TEST_ASSERT_EQUAL_UINT64(targets[t], got);
            esp_err_t err = ESP_OK;
            const size_t left = drain(codec, out, 1000, &err);
            TEST_ASSERT_EQUAL_INT(ESP_OK, err);
            TEST_ASSERT_EQUAL_UINT64((targets[t] > 4 * PACKET_FRAMES ? end : all) - got, left);
        }
        aka_codec_close(codec);
    }
}

// Times as a recorder takes them from a clock are a few milliseconds out; a
// packet that is missing is out by all of its 20.
static void test_uneven_timestamps_are_not_damage(void)
{
    static const size_t sizes[] = {30};
    static const int off[] = {0, 3, -4, 4, 1, -3};
    const size_t segment = start(&plain);
    const size_t body = cluster(0);
    for (unsigned i = 0; i < 30; i++) {
        due_ms = 100 + 20 * i + (unsigned)off[i % 6];
        simple_block(1, LACING_NONE, 1, sizes);
    }
    close_element(body);
    close_element(segment);
    TEST_ASSERT_EQUAL_UINT(30 * PACKET_FRAMES, frames_of(ESP_OK, true));
}

// With steps of 20 ms a missing packet of 20 ms would look like rounding.
static void test_coarse_timestamps_are_unsupported(void)
{
    static const size_t sizes[] = {30};
    static const uint8_t one_ms[] = {0x00, 0x0f, 0x42, 0x40}; // in nanoseconds
    static const uint8_t twenty_ms[] = {0x01, 0x31, 0x2d, 0x00};
    for (unsigned coarse = 0; coarse < 2; coarse++) {
        const size_t segment = start(&plain);
        const size_t info = open_element(0x1549a966);
        element(0x2ad7b1, coarse ? twenty_ms : one_ms, sizeof(one_ms));
        close_element(info);
        const size_t body = cluster(0);
        simple_block(1, LACING_NONE, 1, sizes);
        close_element(body);
        close_element(segment);
        TEST_ASSERT_EQUAL_UINT(coarse ? 0 : PACKET_FRAMES,
                               frames_of(coarse ? ESP_ERR_NOT_SUPPORTED : ESP_OK, true));
    }
}

// As a live muxer may write it: neither the segment nor a cluster has a size,
// and the next element of the segment ends the cluster.
static void test_clusters_without_a_size(void)
{
    static const size_t sizes[] = {30};
    static const uint8_t unknown[] = {0x1f, 0x43, 0xb6, 0x75, 0xff};
    const size_t segment = start(&plain);
    memcpy(file + segment - 4, "\x1f\xff\xff\xff", 4); // all ones: unknown
    for (unsigned c = 0; c < 3; c++) {
        put(unknown, sizeof(unknown));
        number_element(0xe7, 20 * c);
        cluster_ms = 20 * c;
        simple_block(1, LACING_NONE, 1, sizes);
    }
    element(0x1c53bb6b, "cues", 4);
    TEST_ASSERT_EQUAL_UINT(3 * PACKET_FRAMES, frames_of(ESP_OK, true));
    TEST_ASSERT_EQUAL_UINT(3 * PACKET_FRAMES, frames_of(ESP_OK, false));
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          aka_codec_open_src(memory(file, length, true), "mka", &codec));
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 2 * PACKET_FRAMES + 5, &got));
    esp_err_t err = ESP_OK;
    TEST_ASSERT_EQUAL_UINT(PACKET_FRAMES - 5, drain(codec, out, 1000, &err));
    aka_codec_close(codec);
}

static void test_broken_structure_is_an_error(void)
{
    static const size_t sizes[] = {30};
    const size_t segment = start(&plain);
    const size_t body = cluster(0);
    simple_block(1, LACING_NONE, 1, sizes);
    close_element(body);
    close_element(segment);
    // A block that claims to reach behind its cluster.
    file[length - 30 - 4 - 1] = 0xff;
    TEST_ASSERT_EQUAL_UINT(0, frames_of(ESP_FAIL, true));
    // Zeros where an element should start.
    memset(file + length - 30 - 4 - 5, 0, 30 + 4 + 5);
    TEST_ASSERT_EQUAL_UINT(0, frames_of(ESP_FAIL, true));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_kind_of_lacing);
    RUN_TEST(test_lacing_that_does_not_fit_is_damage);
    RUN_TEST(test_the_audio_track_is_picked_and_the_others_passed_over);
    RUN_TEST(test_stripped_headers_are_put_back);
    RUN_TEST(test_what_cannot_be_read_is_unsupported);
    RUN_TEST(test_a_block_group_says_what_is_padding);
    RUN_TEST(test_padding_of_another_track_is_not_taken_from_ours);
    RUN_TEST(test_padding_in_the_middle);
    RUN_TEST(test_uneven_timestamps_are_not_damage);
    RUN_TEST(test_coarse_timestamps_are_unsupported);
    RUN_TEST(test_clusters_without_a_size);
    RUN_TEST(test_broken_structure_is_an_error);
    return UNITY_END();
}
