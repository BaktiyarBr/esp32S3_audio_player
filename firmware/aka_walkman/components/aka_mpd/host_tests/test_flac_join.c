// The joined FLAC stream, decoded by the player's own decoder core. The stream
// is made here: verbatim frames of known samples, numbered from a late place.
#include <stdlib.h>
#include <string.h>

#include "aka_flac_core.h"
#include "aka_mpd_core.h"
#include "aka_mpd_flac.h"
#include "unity.h"

#define BLOCK 64
#define CHANNELS 2
#define FRAMES_MAX 200
#define STREAM_MAX (FRAMES_MAX * (BLOCK * 4 + 32) + 256)
#define STREAMINFO_BYTES 34

unsigned heap_calls; // counted by the FLAC component's heap stand-in
unsigned heap_blocks;
static bool no_memory;

void *aka_mpd_port_alloc(size_t bytes)
{
    return no_memory ? NULL : malloc(bytes);
}

void aka_mpd_port_free(void *memory)
{
    free(memory);
}

// A stream that hands out `piece` bytes at a time and cannot seek.
typedef struct {
    aka_src_t base;
    const uint8_t *data;
    size_t len, pos, piece;
    size_t fail_at; // -1 from there on; 0: never
    size_t again;   // at the end go back here, for ever; 0: the stream ends
    size_t taken;   // bytes handed out
    bool closed;
} pipe_t;

static int pipe_read(aka_src_t *src, void *buffer, size_t len)
{
    pipe_t *pipe = (pipe_t *)src;
    if (pipe->fail_at > 0 && pipe->pos >= pipe->fail_at) {
        return -1;
    }
    if (pipe->again > 0 && pipe->pos >= pipe->len) {
        pipe->pos = pipe->again;
    }
    size_t count = pipe->len - pipe->pos;
    count = count < len ? count : len;
    count = count < pipe->piece ? count : pipe->piece;
    memcpy(buffer, pipe->data + pipe->pos, count);
    pipe->pos += count;
    pipe->taken += count;
    return (int)count;
}

static uint64_t pipe_tell(aka_src_t *src)
{
    return ((pipe_t *)src)->pos;
}

static int64_t pipe_size(aka_src_t *src)
{
    (void)src;
    return AKA_SRC_SIZE_UNKNOWN;
}

static void pipe_close(aka_src_t *src)
{
    ((pipe_t *)src)->closed = true;
}

static uint8_t stream[STREAM_MAX];
static size_t stream_len;
static size_t frame_at[FRAMES_MAX];
static pipe_t input;

static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (uint8_t)(crc & 0x80 ? (crc << 1) ^ 0x07 : crc << 1);
        }
    }
    return crc;
}

static uint16_t crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)(data[i] << 8);
        for (int bit = 0; bit < 8; bit++) {
            crc = (uint16_t)(crc & 0x8000 ? (crc << 1) ^ 0x8005 : crc << 1);
        }
    }
    return crc;
}

static void put(const void *data, size_t len)
{
    memcpy(stream + stream_len, data, len);
    stream_len += len;
}

static void put_byte(unsigned byte)
{
    stream[stream_len++] = (uint8_t)byte;
}

// The n-th sample pair of the frame that was `index`-th made. Every value has
// 0xff bytes now and then, so that frame syncs appear inside frames too.
static int16_t sample(unsigned index, unsigned n, unsigned channel)
{
    return n % 7 == 0 ? (int16_t)0xfff8 : (int16_t)(index * 131 + n * 3 + channel);
}

static void put_header(void)
{
    stream_len = 0;
    put("fLaC", 4);
    put((const uint8_t[]){0x80, 0, 0, STREAMINFO_BYTES}, 4);
    put((const uint8_t[]){0, BLOCK, 0, BLOCK, 0, 0, 0, 0, 0, 0}, 10);
    // 44100 Hz, 2 channels, 16 bits, length unknown.
    const uint64_t packed = (uint64_t)44100 << 44 | (uint64_t)(CHANNELS - 1) << 41
                            | (uint64_t)15 << 36;
    for (int shift = 56; shift >= 0; shift -= 8) {
        put_byte((unsigned)(packed >> shift) & 0xff);
    }
    const uint8_t md5[16] = {0};
    put(md5, sizeof(md5));
}

static void put_frame(unsigned index, unsigned number)
{
    const size_t start = stream_len;
    frame_at[index] = start;
    put((const uint8_t[]){0xff, 0xf8, 0x69, 0x18}, 4);
    if (number < 0x80) {
        put_byte(number);
    } else if (number < 0x800) {
        put_byte(0xc0 | number >> 6);
        put_byte(0x80 | (number & 0x3f));
    } else {
        put_byte(0xe0 | number >> 12);
        put_byte(0x80 | (number >> 6 & 0x3f));
        put_byte(0x80 | (number & 0x3f));
    }
    put_byte(BLOCK - 1);
    put_byte(crc8(stream + start, stream_len - start));
    for (unsigned channel = 0; channel < CHANNELS; channel++) {
        put_byte(0x02); // verbatim
        for (unsigned n = 0; n < BLOCK; n++) {
            const uint16_t value = (uint16_t)sample(index, n, channel);
            put_byte(value >> 8);
            put_byte(value & 0xff);
        }
    }
    const uint16_t sum = crc16(stream + start, stream_len - start);
    put_byte(sum >> 8);
    put_byte(sum & 0xff);
}

static void make_stream(unsigned frames, unsigned first_number)
{
    put_header();
    for (unsigned i = 0; i < frames; i++) {
        put_frame(i, first_number + i);
    }
}

static aka_src_t *open_pipe(size_t piece)
{
    input = (pipe_t){.base = {.read = pipe_read, .tell = pipe_tell, .size = pipe_size,
                              .close = pipe_close},
                     .data = stream, .len = stream_len, .piece = piece};
    return &input.base;
}

// Decodes to the end. Returns the frames decoded; `seen` gets the index that
// each was made as. *err is how it ended.
static unsigned decode(aka_src_t *src, unsigned *seen, esp_err_t *err)
{
    aka_flac_core_t *core = NULL;
    unsigned count = 0;
    *err = aka_flac_core_open(src, &core);
    while (*err == ESP_OK) {
        bool end = false;
        *err = aka_flac_core_next(core, true, &end);
        if (*err != ESP_OK || end) {
            break;
        }
        int32_t out[BLOCK * CHANNELS];
        TEST_ASSERT_EQUAL_size_t(BLOCK, aka_flac_core_take(core, out, BLOCK));
        const unsigned index = (unsigned)(((out[2] >> 16) - 3) / 131);
        for (unsigned n = 0; n < BLOCK; n++) {
            TEST_ASSERT_EQUAL_INT16(sample(index, n, 1), out[n * 2 + 1] >> 16);
        }
        seen[count++] = index;
    }
    aka_flac_core_close(core);
    return count;
}

static unsigned decode_joined(size_t piece, unsigned *seen, esp_err_t *err)
{
    aka_src_t *joined = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_mpd_flac_wrap(open_pipe(piece), &joined));
    const unsigned count = decode(joined, seen, err);
    joined->close(joined);
    TEST_ASSERT_TRUE(input.closed);
    return count;
}

static void test_the_decoder_refuses_a_late_join_without_the_source(void)
{
    make_stream(4, 33);
    unsigned seen[FRAMES_MAX];
    esp_err_t err = ESP_OK;
    TEST_ASSERT_EQUAL_UINT(0, decode(open_pipe(1024), seen, &err));
    TEST_ASSERT_EQUAL(ESP_FAIL, err);
}

static void test_a_late_join_decodes_every_frame(void)
{
    // The old numbers take 2 and 3 bytes, the new ones 1 and then 2.
    make_stream(FRAMES_MAX, 2000);
    const size_t pieces[] = {7, 1024, sizeof(stream)};
    for (size_t p = 0; p < 3; p++) {
        unsigned seen[FRAMES_MAX];
        esp_err_t err = ESP_FAIL;
        TEST_ASSERT_EQUAL_UINT(FRAMES_MAX, decode_joined(pieces[p], seen, &err));
        TEST_ASSERT_EQUAL(ESP_OK, err);
        for (unsigned i = 0; i < FRAMES_MAX; i++) {
            TEST_ASSERT_EQUAL_UINT(i, seen[i]);
        }
    }
}

static void test_a_stream_from_its_start_is_unchanged(void)
{
    make_stream(3, 0);
    aka_src_t *joined = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_mpd_flac_wrap(open_pipe(50), &joined));
    static uint8_t out[STREAM_MAX];
    size_t got = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_read_full(joined, out, sizeof(out), &got));
    TEST_ASSERT_EQUAL_size_t(stream_len, got);
    TEST_ASSERT_EQUAL_MEMORY(stream, out, got);
    TEST_ASSERT_EQUAL_UINT64(stream_len, joined->tell(joined));
    joined->close(joined);
}

static void test_a_damaged_frame_is_left_out(void)
{
    make_stream(6, 40);
    stream[frame_at[2] + 30] ^= 0x55;
    unsigned seen[FRAMES_MAX];
    esp_err_t err = ESP_FAIL;
    const unsigned count = decode_joined(100, seen, &err);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    // The one before it ends where the damaged one begins, so it stays.
    const unsigned expected[] = {0, 1, 3, 4, 5};
    TEST_ASSERT_EQUAL_UINT(5, count);
    TEST_ASSERT_EQUAL_UINT_ARRAY(expected, seen, 5);
}

static void test_half_a_frame_at_either_end_is_left_out(void)
{
    make_stream(5, 9);
    // Cut: the middle of frame 0 up to the middle of frame 4.
    const size_t audio = frame_at[0];
    const size_t middle = audio + (frame_at[1] - audio) / 2;
    memmove(stream + audio, stream + middle, stream_len - middle);
    stream_len -= middle - audio;
    stream_len -= 100;
    unsigned seen[FRAMES_MAX];
    esp_err_t err = ESP_FAIL;
    const unsigned count = decode_joined(64, seen, &err);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    const unsigned expected[] = {1, 2, 3};
    TEST_ASSERT_EQUAL_UINT(3, count);
    TEST_ASSERT_EQUAL_UINT_ARRAY(expected, seen, 3);
}

// Bytes without end that hold no good frame: `unit` is repeated behind the
// stream's header.
static void assert_gives_up(const void *unit, size_t len)
{
    put_header();
    const size_t audio = stream_len;
    for (int i = 0; i < 2000; i++) {
        put(unit, len);
    }
    aka_src_t *joined = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_mpd_flac_wrap(open_pipe(1024), &joined));
    input.again = audio;
    uint8_t out[256];
    int got = 1;
    for (int reads = 0; got > 0 && reads < 100; reads++) {
        got = joined->read(joined, out, sizeof(out));
    }
    TEST_ASSERT_EQUAL_INT(-1, got);
    TEST_ASSERT_EQUAL_INT(-1, joined->read(joined, out, sizeof(out)));
    TEST_ASSERT_LESS_THAN_size_t(400 * 1024, input.taken);
    joined->close(joined);
}

static void test_a_stream_without_a_good_frame_is_given_up(void)
{
    const uint8_t noise[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    assert_gives_up(noise, sizeof(noise));
    uint8_t header[8] = {0xff, 0xf8, 0x69, 0x18, 0, BLOCK - 1, 0, 0};
    header[6] = crc8(header, 6); // a good header with no frame behind it
    assert_gives_up(header, sizeof(header));
}

static void test_a_failing_stream_fails(void)
{
    make_stream(5, 9);
    aka_src_t *joined = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_mpd_flac_wrap(open_pipe(64), &joined));
    input.fail_at = frame_at[3];
    unsigned seen[FRAMES_MAX];
    esp_err_t err = ESP_OK;
    decode(joined, seen, &err);
    TEST_ASSERT_EQUAL(ESP_FAIL, err);
    joined->close(joined);
}

static void test_no_memory_leaves_the_stream_to_its_owner(void)
{
    make_stream(1, 0);
    aka_src_t *joined = NULL;
    no_memory = true;
    TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, aka_mpd_flac_wrap(open_pipe(64), &joined));
    no_memory = false;
    TEST_ASSERT_NULL(joined);
    TEST_ASSERT_FALSE(input.closed);
}

void setUp(void)
{
}

void tearDown(void)
{
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_decoder_refuses_a_late_join_without_the_source);
    RUN_TEST(test_a_late_join_decodes_every_frame);
    RUN_TEST(test_a_stream_from_its_start_is_unchanged);
    RUN_TEST(test_a_damaged_frame_is_left_out);
    RUN_TEST(test_half_a_frame_at_either_end_is_left_out);
    RUN_TEST(test_a_stream_without_a_good_frame_is_given_up);
    RUN_TEST(test_a_failing_stream_fails);
    RUN_TEST(test_no_memory_leaves_the_stream_to_its_owner);
    return UNITY_END();
}
