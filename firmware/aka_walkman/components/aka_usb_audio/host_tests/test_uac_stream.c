// The ring, the samples, the feedback, the loudness and the stream's life on a
// faked audio engine.
#include <string.h>

#include "aka_uac_flow.h"
#include "aka_uac_stream.h"
#include "unity.h"

#define RING_BYTES 65536
#define RATE 48000u

typedef struct {
    int opens;
    int closes;
    bool open;
    bool paused;
    uint32_t rate;
    uint8_t bits;
    uint64_t written;
    uint64_t played;
    uint32_t underruns;
    int32_t largest; // of the samples written
    bool closed_under_us;
    int backlog; // USB frames that arrive while the output opens
} engine_t;

static engine_t engine;
static uint8_t ring_data[RING_BYTES];
static aka_uac_ring_t ring;
static aka_uac_stream_t stream;
static aka_uac_format_t want;
static uint32_t now_ms;

static esp_err_t fake_open(void *ctx, uint32_t rate, uint8_t bits)
{
    engine_t *e = ctx;
    e->opens++;
    e->open = true;
    e->paused = false;
    e->rate = rate;
    e->bits = bits;
    e->closed_under_us = false;
    return ESP_OK;
}

static esp_err_t fake_pause(void *ctx, bool pause)
{
    static const uint8_t packet[1024];
    engine_t *e = ctx;
    e->paused = pause;
    for (int i = 0; !pause && i < e->backlog; i++) {
        TEST_ASSERT_TRUE(aka_uac_ring_push(&ring, packet, 48u * 2u * want.subslot));
    }
    return ESP_OK;
}

static esp_err_t fake_write(void *ctx, const int32_t *frames, size_t n)
{
    engine_t *e = ctx;
    if (e->closed_under_us) {
        return ESP_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < 2 * n; i++) {
        const int32_t size = frames[i] < 0 ? -(frames[i] + 1) : frames[i];
        e->largest = size > e->largest ? size : e->largest;
    }
    e->written += n;
    return ESP_OK;
}

static void fake_close(void *ctx)
{
    engine_t *e = ctx;
    e->closes++;
    e->open = false;
    e->played = e->written; // drained
}

static void fake_played(void *ctx, uint64_t *frames, uint32_t *underruns)
{
    const engine_t *e = ctx;
    *frames = e->played;
    *underruns = e->underruns;
}

static const aka_uac_port_t PORT = {
    .open = fake_open,
    .pause = fake_pause,
    .write = fake_write,
    .close = fake_close,
    .played = fake_played,
    .ctx = &engine,
};

void setUp(void)
{
    memset(&engine, 0, sizeof(engine));
    aka_uac_ring_init(&ring, ring_data, RING_BYTES);
    aka_uac_ring_mark(&ring, 1);
    aka_uac_stream_init(&stream, &PORT, &ring);
    want = (aka_uac_format_t){
        .on = true, .rate = RATE, .bits = 16, .subslot = 2, .generation = 1};
    now_ms = 1000;
}

void tearDown(void) {}

// One USB frame of `frames` samples arrives and is handled; the output takes
// `taken` frames meanwhile.
static void tick(uint32_t frames, uint32_t taken)
{
    static uint8_t packet[1024];
    TEST_ASSERT_TRUE(aka_uac_ring_push(&ring, packet, frames * 2u * want.subslot));
    if (engine.open && !engine.paused) {
        engine.played += taken;
        engine.played = engine.played > engine.written ? engine.written : engine.played;
    }
    now_ms++;
    aka_uac_stream_step(&stream, &want, now_ms);
}

static void test_ring_wraps_and_refuses_what_does_not_fit(void)
{
    uint8_t data[8];
    uint8_t out[8];
    aka_uac_ring_t small;
    aka_uac_ring_init(&small, data, sizeof(data));
    const uint8_t a[] = {1, 2, 3, 4, 5, 6};
    TEST_ASSERT_TRUE(aka_uac_ring_push(&small, a, 6));
    TEST_ASSERT_FALSE(aka_uac_ring_push(&small, a, 3));
    TEST_ASSERT_EQUAL_UINT32(4, aka_uac_ring_pop(&small, out, 4));
    TEST_ASSERT_TRUE(aka_uac_ring_push(&small, a, 6));
    TEST_ASSERT_EQUAL_UINT32(8, aka_uac_ring_pop(&small, out, 8));
    const uint8_t expected[] = {5, 6, 1, 2, 3, 4, 5, 6};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, out, 8);
    aka_uac_ring_clear(&small);
    TEST_ASSERT_EQUAL_UINT32(0, aka_uac_ring_level(&small));
}

static void test_samples_are_left_aligned(void)
{
    int32_t out[2];
    const uint8_t s16[] = {0x34, 0x12, 0x00, 0x80};
    aka_uac_unpack(s16, out, 1, 2);
    TEST_ASSERT_EQUAL_HEX32(0x12340000, out[0]);
    TEST_ASSERT_EQUAL_HEX32(0x80000000, out[1]);
    const uint8_t s24[] = {0x56, 0x34, 0x12, 0xFF, 0xFF, 0xFF};
    aka_uac_unpack(s24, out, 1, 3);
    TEST_ASSERT_EQUAL_HEX32(0x12345600, out[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF00, out[1]);
}

static void test_feedback_asks_for_what_is_missing(void)
{
    TEST_ASSERT_EQUAL_UINT32(48u << 16, aka_uac_feedback(48000, 0));
    TEST_ASSERT_UINT32_WITHIN(1, (441u << 16) / 10, aka_uac_feedback(44100, 0));
    TEST_ASSERT_TRUE(aka_uac_feedback(48000, 100) > 48u << 16);
    TEST_ASSERT_TRUE(aka_uac_feedback(48000, -100) < 48u << 16);
    TEST_ASSERT_EQUAL_UINT32(49u << 16, aka_uac_feedback(48000, 100000));
    TEST_ASSERT_EQUAL_UINT32(47u << 16, aka_uac_feedback(48000, -100000));
}

static void test_feedback_formats(void)
{
    uint8_t out[4];
    TEST_ASSERT_EQUAL_UINT(3, aka_uac_feedback_pack(48u << 16, false, out));
    const uint8_t q14[] = {0x00, 0x00, 0x0C};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(q14, out, 3);
    TEST_ASSERT_EQUAL_UINT(4, aka_uac_feedback_pack(48u << 16, true, out));
    const uint8_t q16[] = {0x00, 0x00, 0x30, 0x00};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(q16, out, 4);
}

static void test_rates_are_named_in_khz(void)
{
    char text[8];
    aka_uac_rate_text(44100, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("44.1", text);
    aka_uac_rate_text(176400, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("176.4", text);
    aka_uac_rate_text(96000, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("96", text);
}

static void test_the_host_never_plays_louder_than_the_player_was(void)
{
    TEST_ASSERT_EQUAL_FLOAT(-30.0f, aka_uac_dac_db(-30.0f, 0, 0));
    TEST_ASSERT_EQUAL_FLOAT(-30.0f, aka_uac_dac_db(-30.0f, INT16_MAX, 0));
    TEST_ASSERT_EQUAL_FLOAT(-42.0f, aka_uac_dac_db(-30.0f, -12 * 256, 0));
    TEST_ASSERT_EQUAL_FLOAT(-80.0f, aka_uac_dac_db(-30.0f, -60 * 256, 0));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, aka_uac_dac_db(6.0f, 0, 0));
    TEST_ASSERT_EQUAL_FLOAT(-60.0f, aka_uac_dac_db(-30.0f, 0, 30));
    TEST_ASSERT_EQUAL_FLOAT(-80.0f, aka_uac_dac_db(-70.0f, -20 * 256, 30));
    TEST_ASSERT_EQUAL_FLOAT(-30.0f, aka_uac_dac_db(-30.0f, 0, -5));
}

#define AHEAD_FRAMES ((AKA_UAC_TARGET_MS + AKA_UAC_DMA_MS) * 48u)

static void test_starts_at_once_with_silence_ahead(void)
{
    static uint8_t loud[48 * 4];
    memset(loud, 0x7F, sizeof(loud));
    TEST_ASSERT_TRUE(aka_uac_ring_push(&ring, loud, sizeof(loud)));
    aka_uac_stream_step(&stream, &want, ++now_ms);
    TEST_ASSERT_EQUAL_INT(1, engine.opens);
    TEST_ASSERT_EQUAL_UINT32(RATE, engine.rate);
    TEST_ASSERT_EQUAL_UINT8(16, engine.bits);
    TEST_ASSERT_FALSE(engine.paused);
    TEST_ASSERT_EQUAL_INT(AKA_UAC_PLAYING, stream.phase);
    TEST_ASSERT_EQUAL_UINT32(AHEAD_FRAMES, (uint32_t)engine.written);
    TEST_ASSERT_EQUAL_INT32(0, engine.largest);
}

static void test_the_sound_comes_in_from_silence(void)
{
    static uint8_t loud[48 * 4];
    memset(loud, 0x7F, sizeof(loud));
    tick(48, 0);
    TEST_ASSERT_TRUE(aka_uac_ring_push(&ring, loud, sizeof(loud)));
    aka_uac_stream_step(&stream, &want, ++now_ms);
    TEST_ASSERT_TRUE(engine.largest > 0);
    TEST_ASSERT_TRUE(engine.largest < 0x7F7F0000 / AKA_UAC_FADE_MS);
    for (int i = 0; i < AKA_UAC_FADE_MS; i++) {
        TEST_ASSERT_TRUE(aka_uac_ring_push(&ring, loud, sizeof(loud)));
        aka_uac_stream_step(&stream, &want, ++now_ms);
    }
    TEST_ASSERT_EQUAL_HEX32(0x7F7F0000, engine.largest);
}

static void play(int ms, uint32_t frames, uint32_t taken)
{
    for (int i = 0; i < ms; i++) {
        tick(frames, taken);
    }
}

static void start_playing(void)
{
    tick(48, 0);
    TEST_ASSERT_EQUAL_INT(AKA_UAC_PLAYING, stream.phase);
    engine.played += AKA_UAC_DMA_MS * 48; // the output's buffer fills at once
    aka_uac_stream_step(&stream, &want, ++now_ms); // the feeder comes round again
}

static void test_a_slow_open_adds_no_latency_and_counts_nothing(void)
{
    engine.backlog = 60; // the output takes 60 ms to open
    start_playing();
    TEST_ASSERT_EQUAL_UINT32(0, aka_uac_ring_level(&ring));
    play(1000, 48, 48);
    const aka_uac_stats_t stats = aka_uac_stream_stats(&stream);
    TEST_ASSERT_UINT32_WITHIN(2, AKA_UAC_TARGET_MS, stats.buffered_ms);
    TEST_ASSERT_EQUAL_UINT32(0, stats.overflows);
    TEST_ASSERT_EQUAL_UINT32(0, stats.underruns);
}

static void test_an_open_longer_than_the_idle_time_keeps_the_stream(void)
{
    tick(48, 0);
    now_ms += 2 * AKA_UAC_IDLE_MS; // the output took that long to open
    aka_uac_stream_step(&stream, &want, now_ms);
    TEST_ASSERT_EQUAL_INT(AKA_UAC_PLAYING, stream.phase);
    TEST_ASSERT_EQUAL_INT(0, engine.closes);
}

static void test_bytes_of_a_newer_format_are_never_played(void)
{
    static uint8_t loud[96 * 6];
    memset(loud, 0x7F, sizeof(loud));
    start_playing();
    play(100, 48, 48);
    const uint64_t before = engine.written;
    aka_uac_ring_mark(&ring, 2); // the host switched; `want` is still the old one
    TEST_ASSERT_TRUE(aka_uac_ring_push(&ring, loud, sizeof(loud)));
    aka_uac_stream_step(&stream, &want, ++now_ms);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)before, (uint32_t)engine.written);
    TEST_ASSERT_EQUAL_INT(AKA_UAC_IDLE, stream.phase);
    TEST_ASSERT_EQUAL_INT32(0, engine.largest);
}

static void test_steady_stream_stays_near_the_target(void)
{
    start_playing();
    play(2000, 48, 48);
    const aka_uac_stats_t stats = aka_uac_stream_stats(&stream);
    TEST_ASSERT_UINT32_WITHIN(2, AKA_UAC_TARGET_MS, stats.buffered_ms);
    TEST_ASSERT_EQUAL_UINT32(0, stats.overflows);
    TEST_ASSERT_EQUAL_UINT32(0, stats.underruns);
    TEST_ASSERT_TRUE(stats.latency_ms <= 60);
    TEST_ASSERT_INT32_WITHIN(100, 0, aka_uac_stream_missing(&stream));
}

static void test_a_fast_host_is_cut_before_the_latency_grows(void)
{
    start_playing();
    play(3000, 49, 48); // feedback ignored: 2 % too fast
    const aka_uac_stats_t stats = aka_uac_stream_stats(&stream);
    TEST_ASSERT_TRUE(stats.overflows > 0);
    TEST_ASSERT_TRUE(stats.latency_ms <= 60);
    TEST_ASSERT_TRUE(aka_uac_stream_missing(&stream) < 0);
}

static void test_underruns_are_counted_while_data_arrives(void)
{
    start_playing();
    engine.underruns += 2;
    tick(48, 48);
    TEST_ASSERT_EQUAL_UINT32(2, aka_uac_stream_stats(&stream).underruns);
}

static void test_no_data_ends_the_stream_without_counting(void)
{
    start_playing();
    engine.underruns += 7; // the output ran dry because the stream ended
    now_ms += AKA_UAC_IDLE_MS;
    aka_uac_stream_step(&stream, &want, now_ms);
    TEST_ASSERT_EQUAL_INT(1, engine.closes);
    TEST_ASSERT_EQUAL_INT(AKA_UAC_IDLE, stream.phase);
    TEST_ASSERT_EQUAL_UINT32(0, aka_uac_stream_stats(&stream).underruns);
    tick(48, 0); // and it resumes
    TEST_ASSERT_EQUAL_INT(2, engine.opens);
}

static void test_another_format_reopens_the_engine(void)
{
    start_playing();
    want = (aka_uac_format_t){
        .on = true, .rate = 96000, .bits = 24, .subslot = 3, .generation = 2};
    aka_uac_ring_mark(&ring, 2);
    tick(96, 0);
    TEST_ASSERT_EQUAL_INT(1, engine.closes);
    TEST_ASSERT_EQUAL_INT(2, engine.opens);
    TEST_ASSERT_EQUAL_UINT32(96000, engine.rate);
    TEST_ASSERT_EQUAL_UINT8(24, engine.bits);
}

static void test_stream_off_closes_and_empties(void)
{
    start_playing();
    want.on = false;
    tick(48, 0);
    TEST_ASSERT_EQUAL_INT(1, engine.closes);
    TEST_ASSERT_EQUAL_UINT32(0, aka_uac_ring_level(&ring));
    TEST_ASSERT_EQUAL_INT(1, engine.opens);
}

static void test_a_short_sound_is_still_let_go(void)
{
    tick(48, 0);
    want.on = false;
    aka_uac_stream_step(&stream, &want, ++now_ms);
    TEST_ASSERT_EQUAL_INT(1, engine.closes);
}

static void test_an_engine_closed_by_someone_else_is_opened_anew(void)
{
    start_playing();
    engine.closed_under_us = true;
    tick(48, 0);
    TEST_ASSERT_EQUAL_INT(AKA_UAC_IDLE, stream.phase);
    tick(48, 0);
    TEST_ASSERT_EQUAL_INT(2, engine.opens);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ring_wraps_and_refuses_what_does_not_fit);
    RUN_TEST(test_samples_are_left_aligned);
    RUN_TEST(test_feedback_asks_for_what_is_missing);
    RUN_TEST(test_feedback_formats);
    RUN_TEST(test_rates_are_named_in_khz);
    RUN_TEST(test_the_host_never_plays_louder_than_the_player_was);
    RUN_TEST(test_starts_at_once_with_silence_ahead);
    RUN_TEST(test_the_sound_comes_in_from_silence);
    RUN_TEST(test_a_slow_open_adds_no_latency_and_counts_nothing);
    RUN_TEST(test_an_open_longer_than_the_idle_time_keeps_the_stream);
    RUN_TEST(test_bytes_of_a_newer_format_are_never_played);
    RUN_TEST(test_steady_stream_stays_near_the_target);
    RUN_TEST(test_a_fast_host_is_cut_before_the_latency_grows);
    RUN_TEST(test_underruns_are_counted_while_data_arrives);
    RUN_TEST(test_no_data_ends_the_stream_without_counting);
    RUN_TEST(test_another_format_reopens_the_engine);
    RUN_TEST(test_stream_off_closes_and_empties);
    RUN_TEST(test_a_short_sound_is_still_let_go);
    RUN_TEST(test_an_engine_closed_by_someone_else_is_opened_anew);
    return UNITY_END();
}
