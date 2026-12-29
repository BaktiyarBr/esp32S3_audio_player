// The sync loop against a simulated output: a crystal that is a little off, an
// output that starts later than planned, time stamps that jitter.
#include <math.h>
#include <string.h>

#include "aka_snap_play.h"
#include "unity.h"

#define RATE 48000
#define BLOCK 480  // the engine's, one tap each
#define CHUNK 960  // 20 ms
#define CHUNK_US 20000
#define LEAD_US 1000000
#define SPAN (1 << 17) // frames of the ring of the simulation, more than one push writes
#define PERIOD 48000   // the stream is a sawtooth of one second: sample = frame * GAIN
#define GAIN 1024
#define AROUND 16      // frames on both sides that have to be ramp, not silence

// The output: what is written is heard at `real_rate`, `extra_us` later than an
// output without delay would, and passes the tap AKA_SNAP_OUTPUT_FRAMES earlier.
static struct {
    int64_t now;
    bool open;
    double real_rate;
    int64_t extra_us;
    int64_t opened_at;
    uint64_t written;
    uint64_t tapped;
    int opens;
    int flushes;
    int drains;
    uint32_t underruns;
    bool starved;
    // What was written, the left channel.
    int32_t ring[SPAN];
    double worst_us; // |heard - target| of the frames after `judge_from`
    int64_t judge_from;
    int64_t first_target;
    uint64_t scanned;
    int scanned_open;
    uint32_t judged;
} sim;

static aka_snap_play_t play;

static bool out_busy(void *ctx)
{
    (void)ctx;
    return false;
}

static esp_err_t out_open(void *ctx, int rate, int bits)
{
    (void)ctx;
    (void)bits;
    TEST_ASSERT_EQUAL(RATE, rate);
    sim.open = true;
    sim.opens++;
    sim.opened_at = sim.now;
    sim.written = 0;
    sim.tapped = 0;
    sim.starved = false;
    return ESP_OK;
}

static esp_err_t out_write(void *ctx, const int32_t *frames, size_t n)
{
    (void)ctx;
    TEST_ASSERT_TRUE(n <= SPAN);
    for (size_t i = 0; i < n; i++) {
        sim.ring[(sim.written + i) % SPAN] = frames[2 * i];
    }
    sim.written += n;
    return ESP_OK;
}

static void out_flush(void *ctx)
{
    (void)ctx;
    sim.open = false;
    sim.flushes++;
}

static void out_drain(void *ctx)
{
    (void)ctx;
    sim.open = false;
    sim.drains++;
}

static uint32_t out_underruns(void *ctx)
{
    (void)ctx;
    return sim.underruns;
}

static int64_t out_now(void *ctx)
{
    (void)ctx;
    return sim.now;
}

void setUp(void)
{
    memset(&sim, 0, sizeof(sim));
    sim.now = 10000000;
    sim.real_rate = RATE;
    const aka_snap_out_t out = {.busy = out_busy,
                                .open = out_open,
                                .write = out_write,
                                .flush = out_flush,
                                .drain = out_drain,
                                .underruns = out_underruns,
                                .now_us = out_now};
    aka_snap_play_init(&play, &out);
}

void tearDown(void) {}

// When the frame at position `at` of the output's stream is heard.
static double heard_us(uint64_t at)
{
    const double output_us = AKA_SNAP_OUTPUT_FRAMES * 1e6 / RATE;
    return (double)sim.opened_at + output_us + (double)sim.extra_us
           + (double)at * 1e6 / sim.real_rate;
}

static void run_tap(void)
{
    const double output_us = AKA_SNAP_OUTPUT_FRAMES * 1e6 / RATE;
    while (sim.open && sim.tapped + BLOCK <= sim.written
           && heard_us(sim.tapped) - output_us <= (double)sim.now) {
        const int64_t at = (int64_t)(heard_us(sim.tapped) - output_us);
        aka_snap_play_measure(&play, at, sim.tapped, BLOCK);
        sim.tapped += BLOCK;
    }
}

typedef struct {
    int64_t jitter_us; // of the time stamps, back and forth
    int seconds;
} stream_t;

// How far off the frame at `at` of the output is, if it is inside the sawtooth.
static void judge(uint64_t at)
{
    const int32_t value = sim.ring[at % SPAN];
    const double rise = (double)sim.ring[(at + AROUND) % SPAN] - sim.ring[(at - AROUND) % SPAN];
    if (fabs(rise - 2.0 * AROUND * GAIN) > GAIN / 4.0) {
        return; // silence, an edge, or a cut
    }
    // Which tooth: the one nearest to what is due.
    const double due = (heard_us(at) - (double)sim.first_target) * RATE / 1e6;
    const double within = (double)value / GAIN;
    const double frame = within + floor((due - within) / PERIOD + 0.5) * PERIOD;
    const double target_us = (double)sim.first_target + frame * 1e6 / RATE;
    const double off = fabs(heard_us(at) - target_us);
    if (target_us >= (double)sim.judge_from) {
        sim.judged++;
        sim.worst_us = off > sim.worst_us ? off : sim.worst_us;
    }
}

// Feeds a stream whose frame k is to be heard at first_target + k / RATE.
static void run(const stream_t *stream, uint32_t first_chunk)
{
    static int32_t chunk[CHUNK * 2];
    const uint32_t chunks = (uint32_t)stream->seconds * 1000000 / CHUNK_US;
    for (uint32_t k = first_chunk; k < first_chunk + chunks; k++) {
        const int64_t target = sim.first_target + (int64_t)k * CHUNK_US;
        const int64_t jitter = k % 2 ? stream->jitter_us : -stream->jitter_us;
        sim.now = target - LEAD_US;
        run_tap();
        aka_snap_play_idle(&play);
        for (size_t i = 0; i < CHUNK; i++) {
            const uint64_t frame = (uint64_t)k * CHUNK + i;
            chunk[2 * i] = (int32_t)(frame % PERIOD) * GAIN;
            chunk[2 * i + 1] = chunk[2 * i];
        }
        TEST_ASSERT_EQUAL(ESP_OK,
                          aka_snap_play_push(&play, chunk, CHUNK, RATE, 16, target + jitter));
        if (sim.scanned_open != sim.opens) {
            sim.scanned_open = sim.opens;
            sim.scanned = AROUND;
        }
        for (; sim.scanned + AROUND < sim.written; sim.scanned++) {
            judge(sim.scanned);
        }
    }
}

static void start(int64_t jitter_us, int seconds, int judge_after_s)
{
    sim.first_target = sim.now + LEAD_US;
    sim.judge_from = sim.first_target + (int64_t)judge_after_s * 1000000;
    const stream_t stream = {.jitter_us = jitter_us, .seconds = seconds};
    run(&stream, 0);
}

static void check_in_sync(void)
{
    TEST_ASSERT_TRUE(sim.judged > RATE);
    TEST_ASSERT_TRUE_MESSAGE(sim.worst_us < 10000, "more than 10 ms off");
    TEST_ASSERT_TRUE(play.ppm >= -AKA_SNAP_PPM_MAX && play.ppm <= AKA_SNAP_PPM_MAX);
    TEST_ASSERT_EQUAL(1, sim.opens);
    TEST_ASSERT_EQUAL(0, sim.flushes);
}

static void test_an_exact_output_is_left_alone(void)
{
    start(0, 60, 2);
    check_in_sync();
    TEST_ASSERT_TRUE(sim.worst_us < 100);
    TEST_ASSERT_INT_WITHIN(1, 0, play.ppm);
}

static void test_a_slow_crystal_is_made_up_for(void)
{
    sim.real_rate = RATE * (1.0 - 100e-6);
    start(0, 300, 5);
    check_in_sync();
    TEST_ASSERT_INT_WITHIN(15, 100, play.ppm);
    TEST_ASSERT_TRUE(sim.worst_us < 2000);
}

static void test_a_fast_crystal_is_made_up_for(void)
{
    sim.real_rate = RATE * (1.0 + 150e-6);
    start(0, 300, 5);
    check_in_sync();
    TEST_ASSERT_INT_WITHIN(20, -150, play.ppm);
    TEST_ASSERT_TRUE(sim.worst_us < 3000);
}

static void test_a_late_start_is_taken_out_in_one_step(void)
{
    sim.extra_us = 40000; // as if the DAC took that long to unmute
    start(0, 60, 5);
    check_in_sync();
    TEST_ASSERT_TRUE(sim.worst_us < 3000);
}

static void test_an_early_output_gets_silence_put_in(void)
{
    sim.extra_us = -25000;
    start(0, 60, 5);
    check_in_sync();
    TEST_ASSERT_TRUE(sim.worst_us < 3000);
}

static void test_jitter_of_the_stamps_is_not_followed(void)
{
    // Stamps 4 ms apart from where they should be, back and forth: under the
    // threshold, so nothing is cut or filled.
    start(2000, 60, 2);
    check_in_sync();
    TEST_ASSERT_TRUE(sim.worst_us < 4000);
}

static void test_a_gap_in_the_stream_becomes_silence(void)
{
    start(0, 10, 2);
    const stream_t rest = {.seconds = 10};
    run(&rest, 500 + 10); // 200 ms are missing
    check_in_sync();
    TEST_ASSERT_TRUE(sim.worst_us < 2000);
}

static void test_a_stall_is_an_underrun_and_a_pause_is_not(void)
{
    start(0, 10, 2);
    const int64_t last = sim.first_target + 499 * CHUNK_US;
    for (sim.now = last - LEAD_US; sim.now < last + 500000; sim.now += 10000) {
        run_tap();
        aka_snap_play_idle(&play);
    }
    TEST_ASSERT_FALSE(sim.open);
    TEST_ASSERT_EQUAL(1, sim.drains);
    // The stream goes on where it was: that was too long to wait.
    static int32_t chunk[CHUNK * 2];
    TEST_ASSERT_EQUAL(ESP_OK, aka_snap_play_push(&play, chunk, CHUNK, RATE, 16, last + CHUNK_US));
    TEST_ASSERT_EQUAL(1, aka_snap_play_underruns(&play));
    // Later it stops and starts with new stamps: no underrun.
    aka_snap_play_stop(&play);
    TEST_ASSERT_EQUAL(ESP_OK, aka_snap_play_push(&play, chunk, CHUNK, RATE, 16, sim.now + LEAD_US));
    TEST_ASSERT_EQUAL(1, aka_snap_play_underruns(&play));
}

// An output that stands still, as when headphones are pulled: what queues up is
// dropped and the stream starts anew.
static void test_a_held_output_starts_anew(void)
{
    start(0, 10, 2);
    static int32_t chunk[CHUNK * 2];
    for (int k = 500; k < 800 && sim.opens == 1; k++) {
        const int64_t target = sim.first_target + (int64_t)k * CHUNK_US;
        sim.now = target - LEAD_US; // and no tap
        TEST_ASSERT_EQUAL(ESP_OK, aka_snap_play_push(&play, chunk, CHUNK, RATE, 16, target));
    }
    TEST_ASSERT_EQUAL(2, sim.opens);
    TEST_ASSERT_EQUAL(1, sim.flushes);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_an_exact_output_is_left_alone);
    RUN_TEST(test_a_slow_crystal_is_made_up_for);
    RUN_TEST(test_a_fast_crystal_is_made_up_for);
    RUN_TEST(test_a_late_start_is_taken_out_in_one_step);
    RUN_TEST(test_an_early_output_gets_silence_put_in);
    RUN_TEST(test_jitter_of_the_stamps_is_not_followed);
    RUN_TEST(test_a_gap_in_the_stream_becomes_silence);
    RUN_TEST(test_a_stall_is_an_underrun_and_a_pause_is_not);
    RUN_TEST(test_a_held_output_starts_anew);
    return UNITY_END();
}
