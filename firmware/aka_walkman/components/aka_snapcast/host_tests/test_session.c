// E-1: the server's messages, and what each one does to the client.
#include <math.h>

#include "aka_snap_session.h"
#include "esp_heap_caps.h"
#include "fixtures.h"
#include "host_log.h"

#define MAC "02:00:00:00:00:01"
#define STAMP_US 100500000LL // of the chunks in the fixtures
#define BUFFER_US 1000000LL
#define LATENCY_US 20000LL // in settings.bin
#define RECORD_FRAMES (192000 * 4)

// ---------------- the fake board ----------------

static struct {
    int64_t now;
    bool open;
    bool busy;
    esp_err_t open_result;
    int rate;
    int bits;
    int opens;
    int flushes;
    int drains;
    uint32_t underruns;
    size_t frames; // written since the last open
    int32_t audio[RECORD_FRAMES * 2];
    // the host side
    int volume;
    int volume_limit;
    uint8_t sent[1024];
    size_t sent_len;
    int sends;
    int infos;
    int reported; // the volume of the last client info
    bool reported_muted;
    int changes;
    int streams;
    char notice[64];
} board;

static bool out_busy(void *ctx)
{
    (void)ctx;
    return board.busy;
}

static esp_err_t out_open(void *ctx, int rate, int bits)
{
    (void)ctx;
    if (board.open_result != ESP_OK) {
        return board.open_result;
    }
    board.open = true;
    board.rate = rate;
    board.bits = bits;
    board.opens++;
    board.frames = 0;
    return ESP_OK;
}

static esp_err_t out_write(void *ctx, const int32_t *frames, size_t n)
{
    (void)ctx;
    TEST_ASSERT_TRUE(board.open);
    TEST_ASSERT_TRUE(board.frames + n <= RECORD_FRAMES);
    memcpy(&board.audio[board.frames * 2], frames, n * 2 * sizeof(*frames));
    board.frames += n;
    return ESP_OK;
}

static void out_flush(void *ctx)
{
    (void)ctx;
    board.open = false;
    board.flushes++;
}

static void out_drain(void *ctx)
{
    (void)ctx;
    board.open = false;
    board.drains++;
}

static uint32_t out_underruns(void *ctx)
{
    (void)ctx;
    return board.underruns;
}

static int64_t out_now(void *ctx)
{
    (void)ctx;
    return board.now;
}

static esp_err_t host_send(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    TEST_ASSERT_TRUE(len >= AKA_SNAP_HEADER_BYTES && len < sizeof(board.sent));
    aka_snap_header_t header;
    aka_snap_header_read(data, &header);
    TEST_ASSERT_EQUAL(len, AKA_SNAP_HEADER_BYTES + header.size);
    board.sends++;
    if (header.type != AKA_SNAP_TIME) {
        memcpy(board.sent, data, len);
        board.sent[len] = '\0';
        board.sent_len = len;
    }
    if (header.type == AKA_SNAP_CLIENT_INFO) {
        board.infos++;
        const char *json = (const char *)board.sent + AKA_SNAP_HEADER_BYTES + 4;
        board.reported_muted = strstr(json, "\"muted\":true") != NULL;
        board.reported = atoi(strstr(json, "\"volume\":") + 9);
    }
    return ESP_OK;
}

static int host_volume(void *ctx)
{
    (void)ctx;
    return board.volume;
}

static void host_set_volume(void *ctx, int volume)
{
    (void)ctx;
    board.volume = volume > board.volume_limit ? board.volume_limit : volume;
}

static void host_notice(void *ctx, const char *text)
{
    (void)ctx;
    snprintf(board.notice, sizeof(board.notice), "%s", text);
}

static void host_changed(void *ctx)
{
    (void)ctx;
    board.changes++;
}

static void host_new_stream(void *ctx)
{
    (void)ctx;
    board.streams++;
}

static aka_snap_session_t session;

static const aka_snap_status_t *status(void)
{
    return aka_snap_session_status(&session);
}

void setUp(void)
{
    memset(&board, 0, sizeof(board));
    board.now = 50000000;
    board.volume = 30;
    board.volume_limit = 100;
    heap_fail_at = 0;
    aka_host_log_reset();
    const aka_snap_out_t out = {.busy = out_busy,
                                .open = out_open,
                                .write = out_write,
                                .flush = out_flush,
                                .drain = out_drain,
                                .underruns = out_underruns,
                                .now_us = out_now};
    const aka_snap_host_t host = {.send = host_send,
                                  .volume = host_volume,
                                  .set_volume = host_set_volume,
                                  .notice = host_notice,
                                  .changed = host_changed,
                                  .new_stream = host_new_stream};
    aka_snap_session_init(&session, &out, &host);
    TEST_ASSERT_EQUAL(ESP_OK, aka_snap_session_connected(&session, MAC, "1.0"));
}

void tearDown(void)
{
    aka_snap_session_disconnected(&session);
}

static esp_err_t receive(const char *name)
{
    fixture_t message = fixture(name);
    const esp_err_t err = aka_snap_session_message(&session, &message.header, message.payload,
                                                   board.now);
    free(message.payload);
    return err;
}

static void tick(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        board.now += 10000;
        aka_snap_session_tick(&session);
    }
}

// The server's clock is `ahead` us ahead of ours; both ways take 2 ms.
static void sync_clock(int64_t ahead)
{
    for (int i = 0; i < AKA_SNAP_CLOCK_SYNCED; i++) {
        aka_snap_session_tick(&session); // sends a time request
        uint8_t payload[8];
        const int64_t c2s = ahead + 2000;
        const uint32_t sec = (uint32_t)(int32_t)(c2s / 1000000);
        const uint32_t usec = (uint32_t)(int32_t)(c2s % 1000000);
        for (int b = 0; b < 4; b++) {
            payload[b] = (uint8_t)(sec >> (8 * b));
            payload[4 + b] = (uint8_t)(usec >> (8 * b));
        }
        const aka_snap_header_t header = {.type = AKA_SNAP_TIME,
                                          .size = 8,
                                          .refers_to = session.time_id,
                                          .sent_us = board.now + ahead - 2000};
        TEST_ASSERT_EQUAL(ESP_OK, aka_snap_session_message(&session, &header, payload, board.now));
        board.now += 20000;
    }
}

// Syncs the clocks so that the fixtures' chunk is to be heard `lead_us` from
// now, when this returns.
static void set_lead(int64_t lead_us)
{
    const int64_t target = board.now + AKA_SNAP_CLOCK_SYNCED * 20000 + lead_us;
    // The chunk's target is stamp - offset + buffer - latency.
    aka_snap_clock_reset(&session.clock);
    sync_clock(STAMP_US + BUFFER_US - LATENCY_US - target);
}

static void start_stream(const char *codec)
{
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings.bin"));
    TEST_ASSERT_EQUAL(ESP_OK, receive(codec));
    set_lead(500000);
}

static size_t lead_frames(int rate)
{
    return (size_t)((500000 - 80000) * (int64_t)rate / 1000000);
}

// ---------------- hello, settings, stream ----------------

static void test_hello_names_the_player(void)
{
    aka_snap_header_t header;
    aka_snap_header_read(board.sent, &header);
    TEST_ASSERT_EQUAL(AKA_SNAP_HELLO, header.type);
    const char *json = (const char *)board.sent + AKA_SNAP_HEADER_BYTES + 4;
    TEST_ASSERT_NOT_NULL(strstr(json, "\"MAC\":\"" MAC "\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"ID\":\"" MAC "\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"SnapStreamProtocolVersion\":2"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), MAC));
}

static void test_settings_do_not_raise_the_volume(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings.bin")); // volume 35, ours is 30
    tick(2000);
    TEST_ASSERT_EQUAL(30, board.volume);
    TEST_ASSERT_EQUAL(1, board.infos);
    TEST_ASSERT_EQUAL(30, board.reported);
    TEST_ASSERT_FALSE(board.reported_muted);
}

static void test_a_lower_volume_is_taken_before_the_first_frame(void)
{
    board.volume = 60;
    aka_snap_volume_init(&session.volume, 60);
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(60, board.volume); // nothing is heard yet
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(35, board.volume);
    TEST_ASSERT_TRUE(board.open);
}

static void test_a_stream_start_is_published(void)
{
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, status()->state);
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL_STRING("PCM 48/16", status()->format);
    TEST_ASSERT_EQUAL(1, board.streams);
    aka_snap_session_name(&session, "Kitchen");
    TEST_ASSERT_EQUAL_STRING("Kitchen", status()->name);
    TEST_ASSERT_TRUE(board.changes >= 2);
}

static void test_a_pcm_chunk_is_played_at_its_time(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, status()->state);
    TEST_ASSERT_EQUAL(48000, board.rate);
    TEST_ASSERT_EQUAL(16, board.bits);
    // Silence up to the chunk's time, then the chunk; the resampler holds back 8.
    TEST_ASSERT_INT_WITHIN(2, lead_frames(48000) + 960 - 8, board.frames);
    const size_t at = board.frames - 952;
    TEST_ASSERT_EQUAL_INT32(0, board.audio[2 * (at - 1)]);
    TEST_ASSERT_EQUAL_INT32(100 * 65536, board.audio[2 * (at + 100)]);
    TEST_ASSERT_EQUAL_INT32(-100 * 65536, board.audio[2 * (at + 100) + 1]);
}

static void test_no_chunk_is_played_before_the_clock_is_known(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings.bin"));
    TEST_ASSERT_EQUAL(ESP_OK, receive("codec_pcm.bin"));
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_FALSE(board.open);
}

static void test_a_chunk_that_is_too_late_is_dropped(void)
{
    start_stream("codec_pcm.bin");
    board.now += 600000;
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_FALSE(board.open);
}

// ---------------- volume and mute ----------------

static void test_a_raised_volume_comes_step_by_step_and_only_when_heard(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings.bin"));
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings_volume.bin")); // 80
    tick(3000);
    TEST_ASSERT_EQUAL(30, board.volume); // nothing is heard
    TEST_ASSERT_EQUAL(ESP_OK, receive("codec_pcm.bin"));
    set_lead(2000000);
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    // Silence before the stream is on the output: nothing to be heard yet.
    aka_snap_session_measure(&session, board.now, 0, 480);
    tick(200);
    TEST_ASSERT_EQUAL(30, board.volume);
    aka_snap_session_measure(&session, board.now, board.frames - 480, 480);
    const int before = board.volume;
    TEST_ASSERT_TRUE(before <= 31);
    for (int i = 0; i < 10; i++) { // the stream keeps coming
        TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
        tick(100);
    }
    TEST_ASSERT_INT_WITHIN(1, before + 10, board.volume);
    // The user turns it down: that is the end of the server's wish.
    board.volume = 20;
    tick(500);
    TEST_ASSERT_EQUAL(20, board.volume);
    TEST_ASSERT_EQUAL(20, board.reported);
}

static void test_what_the_server_raised_goes_back(void)
{
    aka_snap_volume_t volume;
    aka_snap_volume_init(&volume, 30);
    aka_snap_volume_server(&volume, 30);
    aka_snap_volume_server(&volume, 90);
    for (int i = 0; i < 25; i++) {
        const int wanted = aka_snap_volume_tick(&volume, volume.player, true);
        aka_snap_volume_set(&volume, wanted, wanted);
    }
    TEST_ASSERT_EQUAL(55, volume.player);
    TEST_ASSERT_EQUAL(30, aka_snap_volume_leave(&volume, 55));
    TEST_ASSERT_EQUAL(-1, aka_snap_volume_leave(&volume, 70)); // the user's doing
    aka_snap_volume_server(&volume, 10);
    TEST_ASSERT_EQUAL(10, aka_snap_volume_tick(&volume, 55, true)); // down at once
    aka_snap_volume_set(&volume, 10, 10);
    TEST_ASSERT_EQUAL(-1, aka_snap_volume_leave(&volume, 10));
}

static void test_a_limit_of_the_player_is_reported(void)
{
    aka_snap_volume_t volume;
    aka_snap_volume_init(&volume, 40);
    aka_snap_volume_server(&volume, 40);
    aka_snap_volume_server(&volume, 90);
    const int wanted = aka_snap_volume_tick(&volume, 40, true);
    aka_snap_volume_set(&volume, wanted, 40);
    int out = 0;
    TEST_ASSERT_TRUE(aka_snap_volume_report(&volume, &out));
    TEST_ASSERT_EQUAL(40, out);
    TEST_ASSERT_EQUAL(-1, aka_snap_volume_tick(&volume, 40, true));
}

static void test_mute_stops_the_sound_and_unmute_brings_it_back(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_TRUE(board.open);
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings_mute.bin"));
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(1, board.flushes);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, status()->state);
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings_volume.bin"));
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_TRUE(board.open);
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, status()->state);
}

static void test_play_pause_mutes_here_only(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    const int sends = board.infos;
    aka_snap_session_toggle(&session);
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, status()->state);
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    tick(300);
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(sends, board.infos);
    aka_snap_session_toggle(&session);
    set_lead(500000);
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_TRUE(board.open);
}

// ---------------- the end of a stream ----------------

static void test_a_stream_that_stops_is_played_out_without_an_underrun(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    aka_snap_session_measure(&session, board.now, board.frames - 480, 480); // all played
    tick(500);
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(1, board.drains);
    TEST_ASSERT_EQUAL(0, aka_snap_play_underruns(&session.play));
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, status()->state);
}

static void test_stats_every_minute(void)
{
    board.underruns = 7; // before the stream: not ours
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    board.underruns = 9;
    tick(61000);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "I snapcast: stats underruns=2 "));
}

static void test_a_lost_server_means_silence(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    aka_snap_session_disconnected(&session);
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, status()->state);
}

// ---------------- the codecs ----------------

static size_t audio_frames_after_lead(const char *codec, const char *chunk, int rate)
{
    start_stream(codec);
    TEST_ASSERT_EQUAL(ESP_OK, receive(chunk));
    TEST_ASSERT_TRUE_MESSAGE(board.open, codec);
    return board.frames - lead_frames(rate);
}

static int32_t loudest(void)
{
    int32_t peak = 0;
    for (size_t i = 0; i < board.frames * 2; i++) {
        const int32_t value = board.audio[i] < 0 ? -board.audio[i] : board.audio[i];
        peak = value > peak ? value : peak;
    }
    return peak;
}

static void test_flac_chunks_are_decoded(void)
{
    TEST_ASSERT_INT_WITHIN(3, 960 - 8,
                           audio_frames_after_lead("codec_flac.bin", "chunk_flac.bin", 48000));
    TEST_ASSERT_EQUAL_STRING("FLAC 48/16", status()->format);
    // The click at -18 dBFS starts the signal.
    TEST_ASSERT_INT_WITHIN(1 << 23, (int32_t)(0x7fffffff * pow(10, -18 / 20.0)), loudest());
}

static void test_a_chunk_of_two_flac_frames_is_decoded_whole(void)
{
    TEST_ASSERT_INT_WITHIN(3, 1920 - 8,
                           audio_frames_after_lead("codec_flac.bin", "chunk_flac2.bin", 48000));
}

static void test_opus_chunks_are_decoded(void)
{
    TEST_ASSERT_INT_WITHIN(3, 960 - 8,
                           audio_frames_after_lead("codec_opus.bin", "chunk_opus.bin", 48000));
    TEST_ASSERT_EQUAL_STRING("OPUS 48/16", status()->format);
    TEST_ASSERT_TRUE(loudest() > 1 << 24); // the tone at -30 dBFS
}

static void test_24_bit_pcm_at_96000(void)
{
    start_stream("codec_pcm24.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(96000, board.rate);
    TEST_ASSERT_EQUAL(24, board.bits);
    TEST_ASSERT_EQUAL_STRING("PCM 96/24", status()->format);
}

static void test_an_unknown_codec_is_said_and_not_played(void)
{
    start_stream("codec_unknown.bin");
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "snapcast: unsupported codec"));
    TEST_ASSERT_EQUAL_STRING("Snapcast: unsupported codec", board.notice);
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(0, board.streams);
}

static void test_no_memory_is_said(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings.bin"));
    heap_fail_at = heap_calls + 1;
    TEST_ASSERT_EQUAL(ESP_OK, receive("codec_opus.bin"));
    heap_fail_at = 0;
    TEST_ASSERT_EQUAL_STRING("Snapcast: no memory", board.notice);
}

static void test_an_output_that_cannot_open_is_said_once(void)
{
    start_stream("codec_pcm.bin");
    board.open_result = ESP_ERR_NO_MEM;
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL_STRING("Snapcast: no memory", board.notice);
    TEST_ASSERT_FALSE(board.open);
}

static void test_a_busy_output_is_left_alone(void)
{
    start_stream("codec_pcm.bin");
    board.busy = true;
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(0, board.opens);
    board.busy = false;
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(1, board.opens);
}

// A server that mutes, turns up and unmutes with a long buffer must not get the
// volume raised behind the silence.
static void test_the_volume_stays_while_only_silence_is_played(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings_volume.bin")); // 80
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_TRUE(board.open);
    for (size_t at = 0; at + 480 <= lead_frames(48000); at += 480) {
        aka_snap_session_measure(&session, board.now, at, 480);
        tick(10);
    }
    TEST_ASSERT_EQUAL(30, board.volume);
}

static void test_a_chunk_far_ahead_is_not_waited_for(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, receive("settings.bin"));
    TEST_ASSERT_EQUAL(ESP_OK, receive("codec_pcm.bin"));
    set_lead(3600LL * 1000000); // an hour
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_FALSE(board.open);
    TEST_ASSERT_EQUAL(0, board.opens);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "chunk too far ahead"));
}

static void test_a_quieter_volume_goes_in_during_the_leading_silence(void)
{
    start_stream("codec_pcm.bin");
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_TRUE(aka_snap_session_holds_output(&session));
    TEST_ASSERT_FALSE(aka_snap_session_audible(&session));
    aka_snap_volume_server(&session.volume, 12);
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(12, board.volume);
}

static void test_the_volume_of_whoever_else_plays_is_left(void)
{
    start_stream("codec_pcm.bin");
    board.busy = true;
    board.volume = 60; // turned up for the local track
    TEST_ASSERT_EQUAL(ESP_OK, receive("chunk_pcm.bin"));
    TEST_ASSERT_EQUAL(60, board.volume);
}

static void test_a_cut_message_ends_the_connection(void)
{
    fixture_t message = fixture("chunk_pcm.bin");
    message.header.size -= 100;
    TEST_ASSERT_NOT_EQUAL(
        ESP_OK, aka_snap_session_message(&session, &message.header, message.payload, board.now));
    free(message.payload);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_hello_names_the_player);
    RUN_TEST(test_settings_do_not_raise_the_volume);
    RUN_TEST(test_a_lower_volume_is_taken_before_the_first_frame);
    RUN_TEST(test_a_stream_start_is_published);
    RUN_TEST(test_a_pcm_chunk_is_played_at_its_time);
    RUN_TEST(test_no_chunk_is_played_before_the_clock_is_known);
    RUN_TEST(test_a_chunk_that_is_too_late_is_dropped);
    RUN_TEST(test_a_raised_volume_comes_step_by_step_and_only_when_heard);
    RUN_TEST(test_what_the_server_raised_goes_back);
    RUN_TEST(test_a_limit_of_the_player_is_reported);
    RUN_TEST(test_mute_stops_the_sound_and_unmute_brings_it_back);
    RUN_TEST(test_play_pause_mutes_here_only);
    RUN_TEST(test_a_stream_that_stops_is_played_out_without_an_underrun);
    RUN_TEST(test_stats_every_minute);
    RUN_TEST(test_a_lost_server_means_silence);
    RUN_TEST(test_flac_chunks_are_decoded);
    RUN_TEST(test_a_chunk_of_two_flac_frames_is_decoded_whole);
    RUN_TEST(test_opus_chunks_are_decoded);
    RUN_TEST(test_24_bit_pcm_at_96000);
    RUN_TEST(test_an_unknown_codec_is_said_and_not_played);
    RUN_TEST(test_no_memory_is_said);
    RUN_TEST(test_an_output_that_cannot_open_is_said_once);
    RUN_TEST(test_a_busy_output_is_left_alone);
    RUN_TEST(test_the_volume_stays_while_only_silence_is_played);
    RUN_TEST(test_a_chunk_far_ahead_is_not_waited_for);
    RUN_TEST(test_a_quieter_volume_goes_in_during_the_leading_silence);
    RUN_TEST(test_the_volume_of_whoever_else_plays_is_left);
    RUN_TEST(test_a_cut_message_ends_the_connection);
    return UNITY_END();
}
