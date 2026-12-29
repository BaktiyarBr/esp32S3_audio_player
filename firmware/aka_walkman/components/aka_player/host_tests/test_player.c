// The player on the real WAV decoder and a fake output: transport, queue, bad
// tracks, sessions, byte sources and the transform.
#include <stdio.h>
#include <string.h>

#include "aka_player.h"
#include "audio_files.h"
#include "fake_player.h"
#include "host_log.h"
#include "unity.h"

#define RATE 44100u
#define SECOND RATE
#define SHORT_FRAMES 8000u
#define LEFT(i) ((int32_t)((uint32_t)((i) & 0xffff) << 16))

static int fake_next_calls;
static int drain_calls;
static blob_t blob;

static void queue(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

// Where `line` is in the log; fails if it is not there.
static const char *logged(const char *line)
{
    const char *found = strstr(aka_host_log_text(), line);
    TEST_ASSERT_NOT_NULL_MESSAGE(found, line);
    return found;
}

static aka_session_info_t now_playing(void)
{
    aka_session_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_info(&info));
    return info;
}

void setUp(void)
{
    fake_reset();
}

void tearDown(void) {}

// ---------------- transport and queue ----------------

static void test_play_a_file(void)
{
    const char *path = fake_wav("a.wav", 2, RATE, SHORT_FRAMES);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(path));
    logged("play: start file=player_a.wav rate=44100 bits=16\n");
    logged("play: event started\n");
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
    TEST_ASSERT_EQUAL_STRING("local", now_playing().source);
    TEST_ASSERT_EQUAL_STRING("WAV 16/44.1", now_playing().format);
    fake_run(5000);
    logged("play: end file=player_a.wav\n");
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "queue end"));
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_STOPPED, now_playing().state);
    TEST_ASSERT_EQUAL_UINT32(SHORT_FRAMES, fake_audio.written);
    TEST_ASSERT_EQUAL_INT32(LEFT(100), fake_audio.capture[200]);
}

static void test_a_file_that_is_not_there(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_player_play("player_none.wav"));
    logged("play: error file=player_none.wav\n");
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_PLAY_ERROR));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_player_pause());
}

static void test_mono_is_doubled(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(fake_wav("m.wav", 1, RATE, SHORT_FRAMES)));
    fake_run(5000);
    TEST_ASSERT_EQUAL_UINT32(SHORT_FRAMES, fake_audio.written);
    TEST_ASSERT_EQUAL_INT32(LEFT(5000), fake_audio.capture[10000]);
    TEST_ASSERT_EQUAL_INT32(LEFT(5000), fake_audio.capture[10001]);
}

static void test_the_queue_plays_through_to_its_end(void)
{
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    queue(fake_wav("b.wav", 2, 48000, SHORT_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(5000);
    const char *end_a = logged("play: end file=player_a.wav\n");
    TEST_ASSERT_TRUE(logged("play: start file=player_b.wav rate=48000 bits=16\n") > end_a);
    TEST_ASSERT_TRUE(logged("play: queue end\n") > logged("play: end file=player_b.wav\n"));
    TEST_ASSERT_EQUAL_UINT32(2, fake_events_of(AKA_EVENT_PLAY_TRACK_CHANGED));
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_PLAY_STARTED));
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_PLAY_STOPPED));
    TEST_ASSERT_EQUAL_INT32(0, fake_events[0].queue_index);
    TEST_ASSERT_EQUAL_UINT32(48000, (uint32_t)fake_audio.rate);
}

static void test_an_empty_queue_does_not_play(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_player_play_queue());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_player_next());
}

static void test_next_and_prev(void)
{
    queue(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, 10 * SECOND));
    aka_player_play_queue();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);

    fake_run(4000);
    TEST_ASSERT_UINT32_WITHIN(50, 4000, now_playing().position_ms);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev()); // more than 3 s in
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);
    TEST_ASSERT_UINT32_WITHIN(50, 0, now_playing().position_ms);

    fake_run(1000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev());
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next()); // behind the last one
    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_STOPPED, now_playing().state);
}

static void test_pause_and_resume(void)
{
    aka_player_play(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    fake_run(1000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    const uint32_t at = now_playing().position_ms;
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PAUSED, now_playing().state);
    fake_run(2000);
    TEST_ASSERT_EQUAL_UINT32(at, now_playing().position_ms);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    fake_run(1000);
    TEST_ASSERT_UINT32_WITHIN(50, at + 1000, now_playing().position_ms);
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_PLAY_PAUSED));
    TEST_ASSERT_EQUAL_UINT32(2, fake_events_of(AKA_EVENT_PLAY_STARTED));
}

static void test_skipping_while_paused_stays_paused(void)
{
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    queue(fake_wav("b.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    aka_player_pause();
    aka_player_next();
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PAUSED, now_playing().state);
    TEST_ASSERT_TRUE(fake_audio.paused);
    fake_run(3000);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "play: end"));
}

static void test_stop(void)
{
    aka_player_play(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    TEST_ASSERT_FALSE(fake_audio.open);
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_PLAY_STOPPED));
    TEST_ASSERT_EQUAL_UINT32(0, fake_run(1000));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
}

static void test_seek(void)
{
    queue(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, 10 * SECOND));
    aka_player_play_queue();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(5000));
    logged("play: seek ms=5000\n");
    TEST_ASSERT_UINT32_WITHIN(50, 5000, now_playing().position_ms);
    fake_run(1000);
    TEST_ASSERT_UINT32_WITHIN(50, 6000, now_playing().position_ms);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(60000)); // past the end
    logged("play: end file=player_a.wav\n");
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);
}

static void test_position_is_logged_every_ten_seconds(void)
{
    aka_player_play(fake_wav("a.wav", 2, RATE, 25 * SECOND));
    fake_run(30000);
    const char *first = logged("play: pos_ms=");
    const char *second = strstr(first + 1, "play: pos_ms=");
    TEST_ASSERT_NOT_NULL(second);
    TEST_ASSERT_NULL(strstr(second + 1, "play: pos_ms="));
    logged("underruns=0\n");
}

static void test_a_cue_entry_plays_its_part(void)
{
    aka_queue_entry_t entry = {.cue_track = 2, .start_ms = 1000, .end_ms = 2000};
    snprintf(entry.path, sizeof(entry.path), "%s", fake_wav("c.wav", 2, RATE, 3 * SECOND));
    aka_queue_append(&entry);
    aka_player_play_queue();
    logged("play: start file=player_c.wav#2 rate=44100 bits=16\n");
    TEST_ASSERT_EQUAL_UINT32(1000, now_playing().duration_ms);
    fake_run(5000);
    TEST_ASSERT_EQUAL_UINT32(SECOND, fake_audio.written);
    TEST_ASSERT_EQUAL_INT32(LEFT(SECOND), fake_audio.capture[0]);
    logged("play: queue end\n");
}

static void test_repeat_one_on_a_single_file(void)
{
    aka_queue_set_repeat(AKA_REPEAT_ONE);
    aka_player_play(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    fake_run(500);
    TEST_ASSERT_TRUE(fake_audio.written > 2 * SHORT_FRAMES);
    aka_player_stop();
}

// ---------------- bad tracks ----------------

static const char *junk(const char *name)
{
    blob.len = 0;
    put(&blob, "not audio at all, not even close", 32);
    return save(name, &blob);
}

static void test_a_bad_track_is_skipped(void)
{
    queue(junk("bad.flac"));
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    const char *error = logged("play: error file=./bad.flac\n");
    TEST_ASSERT_TRUE(logged("play: start file=player_a.wav") > error);
}

static void test_five_bad_tracks_in_a_row_give_up(void)
{
    for (int i = 0; i < 5; i++) {
        queue(junk("bad.flac"));
    }
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_player_play_queue());
    logged("play: giving up\n");
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "play: start"));
}

static size_t times_logged(const char *line)
{
    size_t count = 0;
    for (const char *at = aka_host_log_text(); (at = strstr(at, line)) != NULL; at++) {
        count++;
    }
    return count;
}

static void test_play_pause_after_giving_up_tries_five_again(void)
{
    for (int i = 0; i < 5; i++) {
        queue(junk("bad.flac"));
    }
    aka_player_play_queue();
    aka_host_log_reset();
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_PLAY_PAUSE, 0));
    TEST_ASSERT_EQUAL_UINT32(5, times_logged("play: error file="));
}

static void test_an_output_that_does_not_start_is_an_error(void)
{
    fake_audio.start_fails = true;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_player_play(fake_wav("a.wav", 2, RATE, 10 * SECOND)));
    logged("play: error file=player_a.wav\n");
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_STOPPED, now_playing().state);
    TEST_ASSERT_TRUE(fake_audio.written <= AKA_PLAYER_CHUNK_FRAMES);
    TEST_ASSERT_FALSE(fake_audio.open);
}

static void test_a_damaged_track_plays_its_good_part_and_moves_on(void)
{
    static uint8_t samples[40000];
    blob.len = 0;
    make_aiff(&blob, 2, RATE, 16, NULL, samples, sizeof(samples), sizeof(samples) / 4);
    blob.len -= sizeof(samples) / 2; // the file ends before the samples do
    queue(save("cut.aiff", &blob));
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(5000);
    const char *error = logged("play: error file=./cut.aiff\n");
    TEST_ASSERT_TRUE(logged("play: start file=player_a.wav") > error);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "play: end file=./cut.aiff"));
}

// ---------------- sources, transform, sessions ----------------

// ---------------- a decoder that cannot seek ----------------

#define NO_SEEK_FRAMES (10 * SECOND)

static uint32_t no_seek_left;
static bool held_during_seek;

static bool no_seek_probe(const uint8_t *head, size_t len)
{
    return len >= 4 && memcmp(head, "NOSK", 4) == 0;
}

static esp_err_t no_seek_open(aka_src_t *src, void **state)
{
    (void)src;
    no_seek_left = NO_SEEK_FRAMES;
    *state = &no_seek_left;
    return ESP_OK;
}

static esp_err_t no_seek_info(void *state, aka_codec_info_t *info)
{
    (void)state;
    *info = (aka_codec_info_t){.sample_rate = RATE, .bit_depth = 16, .channels = 2};
    return ESP_OK;
}

static esp_err_t no_seek_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    (void)state;
    *got = no_seek_left < max_frames ? no_seek_left : max_frames;
    memset(frames, 0, *got * 2 * sizeof(*frames));
    no_seek_left -= (uint32_t)*got;
    return ESP_OK;
}

static esp_err_t no_seek_seek(void *state, uint64_t frame, uint64_t *got)
{
    (void)state;
    (void)frame;
    (void)got;
    held_during_seek = fake_audio.paused;
    return ESP_ERR_NOT_SUPPORTED;
}

static void no_seek_close(void *state)
{
    (void)state;
}

static const struct aka_decoder_ops no_seek_ops = {.open = no_seek_open,
                                                   .info = no_seek_info,
                                                   .read = no_seek_read,
                                                   .seek = no_seek_seek,
                                                   .close = no_seek_close};
AKA_DECODER(noseek, "noseek", "audio/noseek", no_seek_probe, &no_seek_ops);

static void test_a_file_that_cannot_seek_plays_on_and_prev_reopens_it(void)
{
    blob.len = 0;
    put(&blob, "NOSK", 4);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(save("x.noseek", &blob)));
    fake_run(1000);
    const int flushes = fake_audio.flushes;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_player_seek(5000));
    TEST_ASSERT_EQUAL_INT(flushes, fake_audio.flushes);
    TEST_ASSERT_TRUE(held_during_seek);
    TEST_ASSERT_FALSE(fake_audio.paused);
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PLAYING, now_playing().state);
    TEST_ASSERT_UINT32_WITHIN(50, 1000, now_playing().position_ms);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "play: error"));

    fake_run(3000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev()); // more than 3 s in
    TEST_ASSERT_UINT32_WITHIN(50, 0, now_playing().position_ms);
    TEST_ASSERT_EQUAL_UINT32(2, times_logged("play: start file=./x.noseek"));
    aka_player_stop();
}

static void test_prev_that_cannot_reopen_goes_on_with_the_queue(void)
{
    blob.len = 0;
    put(&blob, "NOSK", 4);
    queue(save("y.noseek", &blob));
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(4000);
    remove("./y.noseek");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev());
    logged("play: error file=./y.noseek\n");
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
}

static void test_seeking_in_a_damaged_track_counts_it_once(void)
{
    static uint8_t samples[40000];
    blob.len = 0;
    make_aiff(&blob, 2, RATE, 16, NULL, samples, sizeof(samples), sizeof(samples) / 4);
    blob.len -= sizeof(samples) / 2;
    queue(save("cut.aiff", &blob));
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(0));
    }
    fake_run(5000);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "play: giving up"));
    logged("play: start file=player_a.wav");
}

static void make_source_wav(void)
{
    static int16_t samples[2 * SHORT_FRAMES];
    for (uint32_t i = 0; i < SHORT_FRAMES; i++) {
        samples[2 * i] = (int16_t)i;
        samples[2 * i + 1] = (int16_t)-(int)i;
    }
    blob.len = 0;
    make_wav(&blob, 2, RATE, 16, samples, sizeof(samples));
}

static void test_a_byte_source_of_another_component(void)
{
    const aka_session_info_t info = {.source = "radio", .title = "Station"};
    make_source_wav();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_src(stream_of(&blob), "wav", &info));
    logged("play: start file=radio rate=44100 bits=16\n");
    TEST_ASSERT_EQUAL_STRING("radio", now_playing().source);
    TEST_ASSERT_EQUAL_STRING("Station", now_playing().title);
    TEST_ASSERT_EQUAL_STRING("WAV 16/44.1", now_playing().format);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_player_seek(10));
    fake_run(5000);
    TEST_ASSERT_EQUAL_UINT32(SHORT_FRAMES, fake_audio.written);
    TEST_ASSERT_EQUAL_INT32(LEFT(100), fake_audio.capture[200]);
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

static size_t drop_every_second(void *ctx, const int32_t *in, size_t n, int32_t *out,
                                size_t out_max)
{
    (void)ctx;
    drain_calls += n == 0;
    size_t made = 0;
    for (size_t i = 0; i < n && made < out_max; i += 2, made++) {
        out[2 * made] = in[2 * i];
        out[2 * made + 1] = in[2 * i + 1];
    }
    return made;
}

static void test_a_transform_changes_the_number_of_frames(void)
{
    drain_calls = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_set_transform(drop_every_second, NULL));
    aka_player_play(fake_wav("a.wav", 2, RATE, 4 * SECOND));
    fake_run(1000); // 2 s of the track
    TEST_ASSERT_UINT32_WITHIN(60, 2000, now_playing().position_ms);
    fake_run(5000);
    TEST_ASSERT_EQUAL_UINT32(2 * SECOND, fake_audio.written);
    TEST_ASSERT_EQUAL_INT32(LEFT(2), fake_audio.capture[2]);
    TEST_ASSERT_EQUAL_INT(1, drain_calls);
}

static esp_err_t fake_next(void *ctx)
{
    ++*(int *)ctx;
    return ESP_OK;
}

static void test_commands_reach_only_the_active_session(void)
{
    const aka_session_ops_t ops = {.next = fake_next, .ctx = &fake_next_calls};
    aka_session_t *session = NULL;
    fake_next_calls = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_register("airplay", &ops, &session));
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    queue(fake_wav("b.wav", 2, RATE, SECOND));
    aka_player_play_queue();

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_activate(session));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_activate(session)); // no change
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_SESSION_CHANGED));
    TEST_ASSERT_EQUAL_STRING("airplay", fake_events[fake_event_count - 1].source);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_NEXT, 0));
    TEST_ASSERT_EQUAL_INT(1, fake_next_calls);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "player_b.wav"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_session_cmd(AKA_SESSION_CMD_PREV, 0));

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_activate(NULL));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_NEXT, 0));
    TEST_ASSERT_EQUAL_INT(1, fake_next_calls);
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_session_cmd(AKA_SESSION_CMD_VOLUME, 50));
}

static void test_published_information_is_read_back(void)
{
    const aka_session_ops_t ops = {0};
    aka_session_t *session = NULL;
    aka_session_register("dlna", &ops, &session);
    aka_session_info_t info = {.title = "T",
                               .artist = "A",
                               .album = "B",
                               .format = "MP3",
                               .duration_ms = 1000,
                               .position_ms = 10,
                               .state = AKA_SESSION_PLAYING,
                               .has_cover = true};
    info.cover[AKA_SESSION_COVER_BYTES - 1] = 0x5a;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_publish(session, &info));
    aka_session_activate(session);

    const aka_session_info_t got = now_playing();
    TEST_ASSERT_EQUAL_STRING("dlna", got.source);
    TEST_ASSERT_EQUAL_STRING("T", got.title);
    TEST_ASSERT_EQUAL_STRING("A", got.artist);
    TEST_ASSERT_EQUAL_STRING("B", got.album);
    TEST_ASSERT_EQUAL_UINT32(10, got.position_ms);
    TEST_ASSERT_EQUAL_HEX8(0x5a, got.cover[AKA_SESSION_COVER_BYTES - 1]);

    aka_session_unregister(session); // the local player takes over
    TEST_ASSERT_EQUAL_STRING("local", now_playing().source);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_session_publish(session, &info));
}

static void test_shutdown_pauses(void)
{
    aka_player_play(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    const aka_player_cmd_t command = {.op = AKA_PLAYER_OP_SHUTDOWN};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_port_call(&command));
    TEST_ASSERT_TRUE(fake_audio.paused);
    logged("play: event paused (shutdown)\n");
}

// `dsd` and `tone` open the engine themselves: playing must not take it over.
static void test_play_is_refused_while_another_stream_is_open(void)
{
    const char *path = fake_wav("a.wav", 2, RATE, SHORT_FRAMES);
    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          aka_audio_open(192000, 24, AKA_AUDIO_CHANNELS, AKA_AUDIO_BITPERFECT));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_ALLOWED, aka_player_play(path));
    logged("play: audio is busy\n");
    TEST_ASSERT_TRUE(fake_audio.open); // the other stream is left alone
    TEST_ASSERT_EQUAL_INT(192000, fake_audio.rate);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens);
    TEST_ASSERT_EQUAL_INT(0, fake_audio.flushes);
    TEST_ASSERT_EQUAL_INT(0, fake_audio.closes);
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_STOPPED, now_playing().state);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_audio_close()); // the other one is done
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(path));
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PLAYING, now_playing().state);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_play_a_file);
    RUN_TEST(test_play_is_refused_while_another_stream_is_open);
    RUN_TEST(test_a_file_that_is_not_there);
    RUN_TEST(test_mono_is_doubled);
    RUN_TEST(test_the_queue_plays_through_to_its_end);
    RUN_TEST(test_an_empty_queue_does_not_play);
    RUN_TEST(test_next_and_prev);
    RUN_TEST(test_pause_and_resume);
    RUN_TEST(test_skipping_while_paused_stays_paused);
    RUN_TEST(test_stop);
    RUN_TEST(test_seek);
    RUN_TEST(test_position_is_logged_every_ten_seconds);
    RUN_TEST(test_a_cue_entry_plays_its_part);
    RUN_TEST(test_repeat_one_on_a_single_file);
    RUN_TEST(test_a_bad_track_is_skipped);
    RUN_TEST(test_five_bad_tracks_in_a_row_give_up);
    RUN_TEST(test_play_pause_after_giving_up_tries_five_again);
    RUN_TEST(test_an_output_that_does_not_start_is_an_error);
    RUN_TEST(test_a_damaged_track_plays_its_good_part_and_moves_on);
    RUN_TEST(test_a_file_that_cannot_seek_plays_on_and_prev_reopens_it);
    RUN_TEST(test_prev_that_cannot_reopen_goes_on_with_the_queue);
    RUN_TEST(test_seeking_in_a_damaged_track_counts_it_once);
    RUN_TEST(test_a_byte_source_of_another_component);
    RUN_TEST(test_a_transform_changes_the_number_of_frames);
    RUN_TEST(test_commands_reach_only_the_active_session);
    RUN_TEST(test_published_information_is_read_back);
    RUN_TEST(test_shutdown_pauses);
    return UNITY_END();
}
