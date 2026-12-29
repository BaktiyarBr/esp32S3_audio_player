// The whole client but its two FreeRTOS tasks, against tools/fake_lms.py over
// real sockets, with the real decoders and a fake audio engine: connect, play,
// gapless, the server going away. Needs python3, flac, lame and ffmpeg.
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "fake_board.h"
#include "lyrion/messages.h"
#include "lyrion_decode.h"
#include "lyrion_net.h"
#include "lyrion_source.h"
#include "unity.h"

#define SECONDS "1.5"
#define TRACK_FRAMES 66150 // of them at 44.1 kHz
#define RING_BYTES (256 * 1024)

static lyrion_ring_t ring;
static lyrion_net_t *net;
static lyrion_core_t core;
static pthread_t decoder;
static atomic_bool over;
static pid_t server;
static int server_in = -1;

// ---------------- the calls lyrion_task.c makes on the board ----------------

void lyrion_port_take_output(void) {}

void lyrion_port_decode_start(uint32_t serial, const lyrion_format_t *format)
{
    lyrion_decode_ask_start(serial, format);
}

void lyrion_port_decode_stop(bool flush)
{
    lyrion_decode_ask_stop(flush);
    while (!lyrion_decode_stopped()) {
        usleep(1000);
    }
}

void lyrion_port_decode_pause(bool on)
{
    lyrion_decode_ask_pause(on);
}
void lyrion_port_decode_skip(uint32_t ms)
{
    lyrion_decode_ask_skip(ms);
}
void lyrion_port_decode_status(lyrion_decode_t *out)
{
    lyrion_decode_get(out);
}
int lyrion_port_volume(void)
{
    return fake_board.volume;
}
void lyrion_port_set_volume(int volume)
{
    fake_board.volume = volume;
}
void lyrion_port_publish(const aka_session_info_t *info)
{
    fake_board.info = *info;
}

static void *decode_thread(void *arg)
{
    (void)arg;
    while (!atomic_load(&over)) {
        const uint32_t ms = lyrion_decode_step();
        if (ms > 0) {
            usleep((ms < 5 ? ms : 5) * 1000);
        }
    }
    return NULL;
}

// ---------------- the server ----------------

static uint16_t start_server(const char *format)
{
    const bool encodes = strcmp(format, "wav") != 0 && strcmp(format, "pcm") != 0;
    if (encodes && system("command -v flac lame ffmpeg > /dev/null 2>&1") != 0) {
        TEST_IGNORE_MESSAGE("flac, lame and ffmpeg are needed to make the test files");
    }
    const uint16_t port = (uint16_t)(20000 + getpid() % 20000);
    int pipes[2];
    TEST_ASSERT_EQUAL(0, pipe(pipes));
    server = fork();
    if (server == 0) {
        dup2(pipes[0], STDIN_FILENO);
        close(pipes[1]);
        char first[8];
        char second[8];
        char media[32];
        snprintf(first, sizeof(first), "%u", port);
        snprintf(second, sizeof(second), "%u", port + 1);
        snprintf(media, sizeof(media), "media_%s", format);
        execlp("python3", "python3", "-I", FAKE_LMS, "--bind", "127.0.0.1", "--port", first,
               "--http-port", second, "--media", media, "--format", format, "--tracks", "2",
               "--seconds", SECONDS, "--volume", "90", "--threshold", "16", "--no-discovery",
               "--autoplay", "0.2", (char *)NULL);
        _exit(127);
    }
    close(pipes[0]);
    server_in = pipes[1];
    return port;
}

static void stop_server(void)
{
    if (server > 0) {
        kill(server, SIGKILL);
        waitpid(server, NULL, 0);
        close(server_in);
        server = 0;
    }
}

static void tell_server(const char *line)
{
    TEST_ASSERT_EQUAL((ssize_t)strlen(line), write(server_in, line, strlen(line)));
}

// ---------------- the client ----------------

static void start_client(const char *format)
{
    static uint8_t ring_memory[RING_BYTES];
    static int32_t chunk[2 * LYRION_CHUNK_FRAMES];
    static const uint8_t MAC[LYRION_MAC_BYTES] = {2, 0, 0, 0, 0, 1};
    const uint16_t port = start_server(format);
    fake_board_reset();
    lyrion_ring_init(&ring, ring_memory, sizeof(ring_memory));
    net = lyrion_net_init(malloc(lyrion_net_bytes()), &ring);
    lyrion_decode_init(&ring, chunk);
    lyrion_core_init(&core, MAC);
    atomic_store(&over, false);
    pthread_create(&decoder, NULL, decode_thread, NULL);
    const lyrion_server_t at = {
        .ip4 = inet_addr("127.0.0.1"), .port = port, .http_port = (uint16_t)(port + 1)};
    bool connected = false;
    for (int i = 0; i < 1000 && !connected; i++) { // while it writes its files
        connected = lyrion_net_connect(net, &at);
        if (!connected) {
            usleep(20000);
        }
    }
    TEST_ASSERT_TRUE(connected);
    lyrion_core_connected(&core);
}

// Runs the client until `done` says so; false after `limit_ms`.
static bool run_until(bool (*done)(void), uint32_t limit_ms)
{
    const uint32_t end = lyrion_port_now_ms() + limit_ms;
    while (!done()) {
        if (lyrion_port_now_ms() >= end || !lyrion_net_poll(net, &core, 5)) {
            return done();
        }
    }
    return true;
}

void setUp(void) {}

void tearDown(void)
{
    if (net != NULL) {
        lyrion_core_leave(&core);
        atomic_store(&over, true);
        pthread_join(decoder, NULL);
        lyrion_port_stream_close();
        lyrion_net_disconnect(net);
        free(net);
        net = NULL;
    }
    stop_server();
}

static bool playlist_over(void)
{
    return core.serial == 2 && core.told_ran_dry;
}
static bool playing(void)
{
    return core.heard && fake_board.frames > 4000;
}
static bool paused(void)
{
    return core.paused;
}
static bool stopped(void)
{
    return !core.loaded;
}

// The two tracks as the server made them, one after the other.
static int16_t *source_samples(const char *format, int track)
{
    char path[64];
    snprintf(path, sizeof(path), "media_%s/tone%d.wav", format, track);
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    int16_t *samples = malloc(TRACK_FRAMES * 4);
    TEST_ASSERT_EQUAL(0, fseek(file, 44, SEEK_SET));
    TEST_ASSERT_EQUAL(TRACK_FRAMES, fread(samples, 4, TRACK_FRAMES, file));
    fclose(file);
    return samples;
}

// Every sample of both tracks, in order, in one opening of the output.
static void check_lossless(const char *format)
{
    start_client(format);
    TEST_ASSERT_TRUE(run_until(playlist_over, 20000));
    TEST_ASSERT_EQUAL(1, fake_board.opens);
    TEST_ASSERT_EQUAL(2 * TRACK_FRAMES, fake_board.frames);
    for (int track = 0; track < 2; track++) {
        int16_t *source = source_samples(format, track + 1);
        const int32_t *got = fake_board.kept + 2 * track * TRACK_FRAMES;
        for (size_t i = 0; i < 2 * TRACK_FRAMES; i++) {
            if (got[i] != (int32_t)source[i] * 65536) {
                TEST_ASSERT_EQUAL_INT32((int32_t)source[i] * 65536, got[i]);
            }
        }
        free(source);
    }
    TEST_ASSERT_EQUAL_STRING("Test tone 2", fake_board.info.title);
    TEST_ASSERT_EQUAL(30, fake_board.volume); // the server's 90 did not raise it
}

static void test_flac_plays_bit_exact_and_without_a_gap(void)
{
    check_lossless("flac");
}
static void test_wav_plays_bit_exact_and_without_a_gap(void)
{
    check_lossless("wav");
}
static void test_raw_pcm_plays_bit_exact_and_without_a_gap(void)
{
    check_lossless("pcm");
}

static void test_mp3_keeps_its_length_across_the_join(void)
{
    start_client("mp3");
    TEST_ASSERT_TRUE(run_until(playlist_over, 20000));
    TEST_ASSERT_EQUAL(1, fake_board.opens);
    printf("mp3 frames=%zu of %d\n", fake_board.frames, 2 * TRACK_FRAMES);
    TEST_ASSERT_EQUAL(2 * TRACK_FRAMES, fake_board.frames);
}

static void check_plays(const char *format, size_t at_least)
{
    start_client(format);
    TEST_ASSERT_TRUE(run_until(playlist_over, 20000));
    printf("%s frames=%zu\n", format, fake_board.frames);
    TEST_ASSERT_TRUE(fake_board.frames >= at_least);
}

static void test_vorbis_plays(void)
{
    check_plays("ogg", 2 * TRACK_FRAMES - 4096);
}
static void test_opus_plays(void)
{
    check_plays("opus", 2 * 72000 - 4096);
} // at 48 kHz
static void test_aac_plays(void)
{
    check_plays("aac", 2 * TRACK_FRAMES);
}

static void test_pause_stop_and_play_again(void)
{
    start_client("flac");
    TEST_ASSERT_TRUE(run_until(playing, 10000));
    tell_server("pause\n");
    TEST_ASSERT_TRUE(run_until(paused, 5000));
    tell_server("stop\n");
    TEST_ASSERT_TRUE(run_until(stopped, 5000));
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake_board.info.state);
    tell_server("play 2\n");
    TEST_ASSERT_TRUE(run_until(playing, 10000));
}

static bool never(void)
{
    return false;
}

// The server's PCM stream start and a chunk of its body, as frames.
static void test_a_pcm_chunk_becomes_frames(void)
{
    static uint8_t memory[64];
    static const atomic_bool abort_reads;
    lyrion_msg_t msg;
    lyrion_proto_parse(FIX_STRM_PCM, sizeof(FIX_STRM_PCM), &msg);
    lyrion_pcm_t pcm;
    TEST_ASSERT_TRUE(lyrion_pcm_parse(&msg.start.format, &pcm));
    lyrion_ring_t chunk;
    lyrion_ring_init(&chunk, memory, sizeof(memory));
    uint8_t *at = NULL;
    TEST_ASSERT_TRUE(lyrion_ring_space(&chunk, &at) >= sizeof(FIX_PCM_CHUNK));
    memcpy(at, FIX_PCM_CHUNK, sizeof(FIX_PCM_CHUNK));
    lyrion_ring_commit(&chunk, sizeof(FIX_PCM_CHUNK));
    lyrion_ring_end(&chunk, false);
    lyrion_source_t source;
    lyrion_source_init(&source, &chunk, &abort_reads);
    int32_t frames[2 * 8];
    TEST_ASSERT_EQUAL(4, lyrion_pcm_read(&source, &pcm, frames, 8));
    static const int16_t EXPECTED[] = {0x1000, -0x1000, 0x2000, -0x2000,
                                       0x3000, -0x3000, 0x7fff, -0x8000};
    for (int i = 0; i < 8; i++) {
        TEST_ASSERT_EQUAL_INT32(EXPECTED[i] * 65536, frames[i]);
    }
    TEST_ASSERT_EQUAL(0, lyrion_pcm_read(&source, &pcm, frames, 8));
}

static void test_a_server_that_goes_away_is_noticed(void)
{
    start_client("flac");
    TEST_ASSERT_TRUE(run_until(playing, 10000));
    stop_server();
    const uint32_t before = lyrion_port_now_ms();
    run_until(never, 3000);
    TEST_ASSERT_TRUE(lyrion_port_now_ms() - before < 1000);
    lyrion_core_lost(&core);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake_board.info.state);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    UNITY_BEGIN();
    RUN_TEST(test_a_pcm_chunk_becomes_frames);
    RUN_TEST(test_flac_plays_bit_exact_and_without_a_gap);
    RUN_TEST(test_wav_plays_bit_exact_and_without_a_gap);
    RUN_TEST(test_raw_pcm_plays_bit_exact_and_without_a_gap);
    RUN_TEST(test_mp3_keeps_its_length_across_the_join);
    RUN_TEST(test_vorbis_plays);
    RUN_TEST(test_opus_plays);
    RUN_TEST(test_aac_plays);
    RUN_TEST(test_pause_stop_and_play_again);
    RUN_TEST(test_a_server_that_goes_away_is_noticed);
    return UNITY_END();
}
