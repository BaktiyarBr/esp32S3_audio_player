// What the encoder added at both ends of an MP3 or M4A track is not played.
#include <stdio.h>
#include <string.h>

#include "aka_player_priv.h"
#include "aka_player_track.h"
#include "aka_player_trim.h"
#include "audio_files.h"
#include "unity.h"
#include "vectors.h"

#define RATE 44100u
#define MP3_DELAY 576u
#define MP3_PADDING 1152u
#define MP3_DECODER_DELAY 529u
#define MPEG_FRAME 1152u
#define EDIT_SKIP 1105u // media frames the edit list of the M4A skips,
#define EDIT_FRAMES 11025u // and what it then plays (0.25 s)

// A decoder that says what its tag says; each sample is its frame number.
static struct {
    uint32_t total;
    uint32_t at;
} tagged;

static int32_t frames[AKA_PLAYER_CHUNK_FRAMES * 2];
static blob_t blob;

static bool tagged_probe(const uint8_t *head, size_t len)
{
    return len >= 4 && memcmp(head, "TAGD", 4) == 0;
}

static esp_err_t tagged_open(aka_src_t *src, void **state)
{
    (void)src;
    tagged.at = 0;
    *state = &tagged;
    return ESP_OK;
}

static esp_err_t tagged_info(void *state, aka_codec_info_t *info)
{
    (void)state;
    *info = (aka_codec_info_t){.sample_rate = RATE,
                               .bit_depth = 16,
                               .channels = 2,
                               .total_frames = tagged.total,
                               .encoder_delay = MP3_DELAY,
                               .encoder_padding = MP3_PADDING};
    return ESP_OK;
}

static esp_err_t tagged_read(void *state, int32_t *out, size_t max_frames, size_t *got)
{
    (void)state;
    const uint32_t left = tagged.total - tagged.at;
    *got = left < max_frames ? left : max_frames;
    for (size_t i = 0; i < *got; i++) {
        out[2 * i] = out[2 * i + 1] = (int32_t)(tagged.at + i);
    }
    tagged.at += (uint32_t)*got;
    return ESP_OK;
}

static esp_err_t tagged_seek(void *state, uint64_t frame, uint64_t *got)
{
    (void)state;
    tagged.at = frame < tagged.total ? (uint32_t)frame : tagged.total;
    *got = tagged.at;
    return ESP_OK;
}

static void tagged_close(void *state)
{
    (void)state;
}

static const struct aka_decoder_ops tagged_ops = {.open = tagged_open,
                                                  .info = tagged_info,
                                                  .read = tagged_read,
                                                  .seek = tagged_seek,
                                                  .close = tagged_close};
AKA_DECODER(tagged, "mp3", "audio/mpeg", tagged_probe, &tagged_ops);

// Reads the track to its end; `*first` gets its first sample.
static uint64_t decode(aka_player_track_t *track, int32_t *first)
{
    uint64_t count = 0;
    bool done = false;
    while (!done) {
        size_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_track_read(track, frames, &got, &done));
        if (count == 0 && got > 0 && first != NULL) {
            *first = frames[0];
        }
        count += got;
    }
    return count;
}

static const char *tagged_file(uint32_t total)
{
    tagged.total = total;
    blob.len = 0;
    put(&blob, "TAGD", 4);
    return save("t.mp3", &blob);
}

static aka_queue_entry_t entry_of(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    return entry;
}

void setUp(void) {}

void tearDown(void) {}

static void test_mp3_loses_delay_and_padding(void)
{
    static const uint32_t audio[] = {1000, 1000 * MPEG_FRAME};
    for (size_t i = 0; i < sizeof(audio) / sizeof(audio[0]); i++) {
        const uint32_t total = MP3_DELAY + audio[i] + MP3_PADDING;
        const aka_queue_entry_t entry = entry_of(tagged_file(total));
        aka_player_track_t track;
        int32_t first = -1;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_track_open(&track, &entry));
        TEST_ASSERT_EQUAL_UINT64(total - MP3_DELAY - MP3_PADDING, decode(&track, &first));
        // The decoder's own delay moves the sound, it does not shorten it.
        TEST_ASSERT_EQUAL_INT32(MP3_DELAY + MP3_DECODER_DELAY, first);
        aka_player_track_close(&track);
    }
}

static void test_a_seek_in_an_mp3_counts_from_where_the_sound_starts(void)
{
    const aka_queue_entry_t entry = entry_of(tagged_file(MP3_DELAY + 2 * RATE + MP3_PADDING));
    aka_player_track_t track;
    int32_t first = -1;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_track_open(&track, &entry));
    TEST_ASSERT_EQUAL_UINT32(2000, aka_player_track_duration_ms(&track));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_track_seek(&track, 1000));
    TEST_ASSERT_EQUAL_UINT64(RATE, decode(&track, &first));
    TEST_ASSERT_EQUAL_INT32(MP3_DELAY + MP3_DECODER_DELAY + RATE, first);
    aka_player_track_close(&track);
}

static uint8_t *find(uint8_t *data, size_t len, const char *name)
{
    for (size_t i = 0; i + 4 <= len; i++) {
        if (memcmp(data + i, name, 4) == 0) {
            return data + i;
        }
    }
    return NULL;
}

// The AAC of the decoder's tests, its edit list moved from 1024 to 1105.
static void test_m4a_plays_what_its_edit_list_says(void)
{
    static uint8_t file[sizeof(aac_lc_m4a)];
    memcpy(file, aac_lc_m4a, sizeof(file));
    uint8_t *elst = find(file, sizeof(file), "elst");
    TEST_ASSERT_NOT_NULL(elst);
    // Name, version and flags, entry count, segment duration, then media time.
    uint8_t *media_time = elst + 16;
    TEST_ASSERT_EQUAL_UINT8(0, elst[4]); // version 0: 32-bit fields
    TEST_ASSERT_EQUAL_UINT8(1024 >> 8, media_time[2]);
    media_time[2] = (uint8_t)(EDIT_SKIP >> 8);
    media_time[3] = (uint8_t)(EDIT_SKIP & 0xff);
    blob.len = 0;
    put(&blob, file, sizeof(file));
    const aka_queue_entry_t entry = entry_of(save("e.m4a", &blob));
    aka_player_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_track_open(&track, &entry));
    TEST_ASSERT_EQUAL_UINT32(EDIT_SKIP - 1024, track.info.encoder_delay);
    TEST_ASSERT_EQUAL_UINT64(EDIT_FRAMES, decode(&track, NULL));
    aka_player_track_close(&track);
}

static void test_no_tag_no_trim_and_nonsense_is_left_alone(void)
{
    const aka_codec_info_t plain = {.total_frames = 1000};
    TEST_ASSERT_EQUAL_UINT64(0, aka_player_trim(&plain, "flac").first);
    TEST_ASSERT_EQUAL_UINT64(0, aka_player_trim(&plain, "mp3").first);
    TEST_ASSERT_EQUAL_UINT64(0, aka_player_trim(&plain, "mp3").end);
    const aka_codec_info_t nonsense = {
        .total_frames = 1000, .encoder_delay = 576, .encoder_padding = 1152};
    TEST_ASSERT_EQUAL_UINT64(0, aka_player_trim(&nonsense, "mp3").first);
    TEST_ASSERT_EQUAL_UINT64(0, aka_player_trim(&nonsense, "mp3").end);
    const aka_codec_info_t unknown_length = {.encoder_delay = 576, .encoder_padding = 1152};
    TEST_ASSERT_EQUAL_UINT64(1105, aka_player_trim(&unknown_length, "audio/mpeg").first);
    TEST_ASSERT_EQUAL_UINT64(0, aka_player_trim(&unknown_length, "audio/mpeg").end);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mp3_loses_delay_and_padding);
    RUN_TEST(test_a_seek_in_an_mp3_counts_from_where_the_sound_starts);
    RUN_TEST(test_m4a_plays_what_its_edit_list_says);
    RUN_TEST(test_no_tag_no_trim_and_nonsense_is_left_alone);
    return UNITY_END();
}
