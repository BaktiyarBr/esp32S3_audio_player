// Spoken mode behind the real player and aka_dsp: resume and saving, speed
// (with ReplayGain still applied, and music left bit exact), skips, chapters,
// the keys and the list.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_dsp_priv.h"
#include "aka_player.h"
#include "aka_spoken.h"
#include "dsd_files.h"
#include "fake_player.h"
#include "fake_system.h"
#include "spk_chain.h"
#include "spk_engine.h"
#include "spk_hooks.h"
#include "spk_library.h"
#include "spk_port.h"
#include "spk_store.h"
#include "unity.h"

#define RATE 44100u
#define LEVEL 0x4000 // of the constant files

// ---------------- the port ----------------

static uint32_t now_ms = 100000;

void spk_port_lock(spk_lock_t lock)
{
    (void)lock;
}
void spk_port_unlock(spk_lock_t lock)
{
    (void)lock;
}
void *spk_port_alloc(size_t bytes)
{
    return malloc(bytes);
}
void spk_port_free(void *memory)
{
    free(memory);
}
int64_t spk_port_now_us(void)
{
    return (int64_t)now_ms * 1000;
}
void spk_port_do(spk_do_t act)
{
    spk_hooks_act(act);
}

// As aka_dsp_port_idf.c does it.
esp_err_t __real_aka_audio_open(int rate, int bits, int channels, uint32_t flags);
esp_err_t __wrap_aka_audio_open(int rate, int bits, int channels, uint32_t flags);

esp_err_t __wrap_aka_audio_open(int rate, int bits, int channels, uint32_t flags)
{
    const esp_err_t err = __real_aka_audio_open(rate, bits, channels, flags);
    if (err == ESP_OK) {
        aka_dsp_stream_opened(rate, bits, flags);
    }
    return err;
}

// ---------------- the card ----------------

static char root[256];

static const char *on_card(const char *name)
{
    static char paths[8][320];
    static int next;
    char *path = paths[next++ % 8];
    snprintf(path, sizeof(paths[0]), "%s/%s", root, name);
    return path;
}

static void le(FILE *file, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        fputc((int)(value >> (8 * i) & 0xff), file);
    }
}

// A stereo 16-bit WAV. `ramp`: the sample is the frame number, else LEVEL.
static const char *wav(const char *name, uint32_t rate, uint32_t seconds, bool ramp)
{
    const char *path = on_card(name);
    const uint32_t frames = rate * seconds;
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fputs("RIFF", file);
    le(file, 36 + frames * 4, 4);
    fputs("WAVEfmt ", file);
    le(file, 16, 4);
    le(file, 1, 2);
    le(file, 2, 2);
    le(file, rate, 4);
    le(file, rate * 4, 4);
    le(file, 4, 2);
    le(file, 16, 2);
    fputs("data", file);
    le(file, frames * 4, 4);
    for (uint32_t i = 0; i < frames; i++) {
        const uint32_t v = ramp ? i & 0xffff : LEVEL;
        le(file, v, 2);
        le(file, v, 2);
    }
    fclose(file);
    return path;
}

void setUp(void)
{
    char cwd[200];
    TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd)));
    snprintf(root, sizeof(root), "%s/card", cwd);
    (void)mkdir(root, 0775);
    (void)mkdir(on_card("Podcasts"), 0775);
    (void)mkdir(on_card("Music"), 0775);
    (void)remove(on_card(".aka/positions.db"));
    (void)remove(on_card("Podcasts/book.cue"));
    (void)remove(on_card("Podcasts/talk.dsf"));

    fake_reset();
    fake_system_reset();
    aka_dsp_control_reset();
    aka_dsp_start();
    spk_engine_reset();
    spk_hooks_reset();
    spk_engine_init(root);
}

void tearDown(void)
{
    aka_player_stop();
}

// The player and the component work for `ms`.
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 100) {
        fake_run(100);
        now_ms += 100;
        spk_engine_tick(now_ms);
    }
}

static void play(const char *path)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(path));
    run(200);
}

static uint32_t position(void)
{
    aka_session_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_info(&info));
    return info.position_ms;
}

static spk_pos_t stored(const char *path)
{
    struct stat info;
    spk_pos_t pos = {0};
    TEST_ASSERT_EQUAL_INT(0, stat(path, &info));
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_get(root, path, (uint64_t)info.st_size, &pos));
    return pos;
}

static void remember(const char *path, uint32_t ms, uint32_t duration_ms)
{
    struct stat info;
    TEST_ASSERT_EQUAL_INT(0, stat(path, &info));
    const spk_pos_t pos = spk_pos_make((uint64_t)info.st_size, ms, duration_ms);
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_put(root, path, &pos));
}

// ---------------- resume and saving ----------------

static void test_a_spoken_file_resumes_5_s_before_where_it_was(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 60, true);
    remember(book, 20000, 60000);
    play(book);
    TEST_ASSERT_UINT32_WITHIN(400, 15200, position());
}

static void test_a_file_of_another_size_starts_at_the_start(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 60, true);
    remember(book, 20000, 60000);
    wav("Podcasts/book.wav", RATE, 61, true);
    play(book);
    TEST_ASSERT_UINT32_WITHIN(300, 200, position());
}

static void test_music_does_not_resume_and_is_not_remembered(void)
{
    const char *song = wav("Music/song.wav", RATE, 60, true);
    remember(song, 20000, 60000);
    play(song);
    TEST_ASSERT_UINT32_WITHIN(300, 200, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(40000));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    run(500);
    TEST_ASSERT_EQUAL_UINT32(20000, stored(song).position_ms);
}

static void test_saved_every_15_s_on_pause_and_on_stop(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    play(book);
    run(14000);
    struct stat info;
    spk_pos_t pos;
    TEST_ASSERT_EQUAL_INT(0, stat(book, &info));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND,
                          spk_store_get(root, book, (uint64_t)info.st_size, &pos));
    run(2000);
    TEST_ASSERT_UINT32_WITHIN(700, 15000, stored(book).position_ms);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(20000));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    run(300);
    TEST_ASSERT_UINT32_WITHIN(100, 20000, stored(book).position_ms);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    run(2000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    run(300);
    TEST_ASSERT_UINT32_WITHIN(300, 22000, stored(book).position_ms);
    TEST_ASSERT_FALSE(stored(book).finished);
}

static void test_played_to_the_end_is_finished_and_starts_again(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 40, true);
    play(book);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(11000)); // 29 s from the end
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    run(300);
    TEST_ASSERT_TRUE(stored(book).finished);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    run(300);
    play(book);
    TEST_ASSERT_UINT32_WITHIN(300, 200, position());
}

static void test_shutdown_saves_where_it_is(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 60, true);
    play(book);
    run(3000);
    spk_engine_save();
    TEST_ASSERT_UINT32_WITHIN(500, 3200, stored(book).position_ms);
}

// ---------------- speed ----------------

static void test_faster_moves_through_the_file_faster(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.5f));
    play(book);
    TEST_ASSERT_TRUE(spk_chain_installed());
    const uint32_t from = position();
    run(10000);
    TEST_ASSERT_UINT32_WITHIN(400, from + 15000, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    run(300);
    TEST_ASSERT_UINT32_WITHIN(400, from + 15000, stored(book).position_ms);
}

static void test_a_change_of_speed_keeps_the_place(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    play(book);
    run(20000);
    uint32_t at = position();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(2.0f));
    TEST_ASSERT_UINT32_WITHIN(200, at, position());
    run(5000);
    TEST_ASSERT_UINT32_WITHIN(500, at + 10000, position());
    at = position();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(0.75f));
    TEST_ASSERT_UINT32_WITHIN(200, at, position());
    run(4000);
    TEST_ASSERT_UINT32_WITHIN(400, at + 3000, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.0f));
    TEST_ASSERT_FALSE(spk_chain_installed());
    at = position();
    run(2000);
    TEST_ASSERT_UINT32_WITHIN(300, at + 2000, position());
}

static void test_only_the_listed_speeds(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_spoken_set_speed(1.1f));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_spoken_set_speed(0.0f));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_spoken_set_speed(4.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, aka_spoken_speed());
}

// Every captured frame is at most `most` in both channels, and at least one is
// within two steps of it.
static void check_level(int32_t most)
{
    const size_t n = fake_audio.written < FAKE_CAPTURE_FRAMES ? fake_audio.written
                                                              : FAKE_CAPTURE_FRAMES;
    int32_t top = INT32_MIN;
    for (size_t i = 0; i < 2 * n; i++) {
        top = fake_audio.capture[i] > top ? fake_audio.capture[i] : top;
    }
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_INT32_WITHIN(2 << 16, most, top);
}

static void test_replaygain_stays_at_every_speed(void)
{
    const char *book = wav("Podcasts/gain.wav", RATE, 10, false);
    fake_tag("gain.wav", -6.0206f, 0.4f);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.5f));
    play(book);
    TEST_ASSERT_TRUE(spk_chain_installed());
    check_level((LEVEL / 2) << 16);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.0f));
    fake_audio.written = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(0));
    run(200);
    TEST_ASSERT_FALSE(spk_chain_installed());
    check_level((LEVEL / 2) << 16);
}

static void check_exact(uint32_t frames)
{
    TEST_ASSERT_EQUAL_UINT32(frames, fake_audio.written);
    const uint32_t n = frames < FAKE_CAPTURE_FRAMES ? frames : FAKE_CAPTURE_FRAMES;
    for (uint32_t i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_INT32((int32_t)((i & 0xffff) << 16), fake_audio.capture[2 * i]);
    }
}

static void test_at_1_0_a_spoken_file_is_bit_exact(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 1, true);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(book));
    run(3000);
    check_exact(RATE);
}

static void test_music_is_bit_exact_with_a_speed_set(void)
{
    const char *song = wav("Music/song.wav", RATE, 1, true);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.5f));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(song));
    run(3000);
    TEST_ASSERT_FALSE(spk_chain_installed());
    check_exact(RATE);
}

static void queue(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

// Music joined behind a book while the stretcher is in: passed through.
static void test_music_joined_behind_a_book_is_not_stretched(void)
{
    queue(wav("Podcasts/book.wav", RATE, 20, false));
    queue(wav("Music/song.wav", RATE, 20, true));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(2.0f));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run(200);
    TEST_ASSERT_TRUE(spk_chain_installed());
    run(15000); // the book takes 10 s
    TEST_ASSERT_FALSE(spk_chain_installed());
    TEST_ASSERT_UINT32_WITHIN(600, 5000, position());
    TEST_ASSERT_TRUE(stored(on_card("Podcasts/book.wav")).finished);
}

static void test_a_higher_rate_cannot_be_stretched(void)
{
    const char *book = wav("Podcasts/hires.wav", 96000, 5, true);
    play(book);
    TEST_ASSERT_FALSE(aka_spoken_speed_available());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_spoken_set_speed(1.5f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, aka_spoken_speed());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.0f));
}

static void test_a_set_speed_is_left_out_for_a_higher_rate(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.5f));
    play(wav("Podcasts/hires.wav", 96000, 5, true));
    TEST_ASSERT_FALSE(spk_chain_installed());
    run(1000);
    TEST_ASSERT_UINT32_WITHIN(300, 1200, position());
}

// A stereo DSD64 file of `seconds`.
static const char *dsf(const char *name, uint32_t seconds)
{
    // The builder writes where TMPDIR says.
    TEST_ASSERT_EQUAL_INT(0, setenv("TMPDIR", on_card("Podcasts"), 1));
    char made[DSD_PATH_MAX];
    const dsd_spec_t spec = {.rate = 2822400, .channels = 2, .bytes = 352800u * seconds};
    dsd_write_dsf(made, &spec);
    const char *path = on_card(name);
    TEST_ASSERT_EQUAL_INT(0, rename(made, path));
    return path;
}

// DSD goes past the player's transform: it has the place kept, but no speed.
static void test_a_dsd_file_resumes_but_has_no_speed(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.5f));
    play(wav("Podcasts/book.wav", RATE, 60, true));
    TEST_ASSERT_TRUE(spk_chain_installed());

    char talk[320]; // on_card() reuses its buffers
    snprintf(talk, sizeof(talk), "%s", dsf("Podcasts/talk.dsf", 10));
    remember(talk, 8000, 90000);
    play(talk);
    TEST_ASSERT_FALSE(spk_chain_installed());
    TEST_ASSERT_FALSE(aka_spoken_speed_available());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_spoken_set_speed(2.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, aka_spoken_speed());
    TEST_ASSERT_UINT32_WITHIN(500, 3200, position());
    const uint32_t at = position();
    run(2000);
    TEST_ASSERT_UINT32_WITHIN(300, at + 2000, position());
    TEST_ASSERT_EQUAL_INT(0, fake_dac.wrong_mode);
    TEST_ASSERT_EQUAL_INT(0, fake_dac.broken_markers);

    spk_library_scan(root, NULL);
    aka_spoken_item_t item;
    bool listed = false;
    for (size_t i = 0; aka_spoken_item(i, &item); i++) {
        listed = listed || strcmp(item.path, talk) == 0;
    }
    TEST_ASSERT_TRUE(listed);

    play(on_card("Podcasts/book.wav")); // the set speed applies again
    TEST_ASSERT_TRUE(spk_chain_installed());
}

// ---------------- skips, keys and chapters ----------------

static void test_skips_at_speed(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_set_speed(1.25f));
    play(book);
    uint32_t at = position();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_skip(30));
    TEST_ASSERT_UINT32_WITHIN(200, at + 30000, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_skip(-15));
    TEST_ASSERT_UINT32_WITHIN(300, at + 15000, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_skip(-600));
    TEST_ASSERT_UINT32_WITHIN(200, 0, position());
}

static void key(aka_key_id_t id, aka_key_action_t action)
{
    const aka_event_key_t event = {.key = id, .action = action};
    spk_hooks_key(&event);
}

static void test_the_track_keys_skip_while_a_book_plays(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    play(book);
    key(AKA_KEY_MX3, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_NEXT, 0));
    key(AKA_KEY_MX3, AKA_KEY_RELEASE);
    TEST_ASSERT_UINT32_WITHIN(400, 30200, position());
    key(AKA_KEY_MX2, AKA_KEY_PRESS);
    key(AKA_KEY_MX2, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_PREV, 0));
    TEST_ASSERT_UINT32_WITHIN(500, 15200, position());
}

static void test_the_track_keys_change_tracks_for_music(void)
{
    queue(wav("Music/a.wav", RATE, 20, true));
    queue(wav("Music/b.wav", RATE, 20, true));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run(200);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_NEXT, 0));
    TEST_ASSERT_EQUAL_INT(1, aka_queue_current());
}

static void text(const char *name, const char *content)
{
    FILE *file = fopen(on_card(name), "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs(content, file);
    fclose(file);
}

static void test_chapters_of_the_file_that_plays(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    text("Podcasts/book.cue", "FILE \"book.wav\" WAVE\nTRACK 01 AUDIO\nTITLE \"One\"\n"
                              "INDEX 01 00:00:00\nTRACK 02 AUDIO\nTITLE \"Two\"\n"
                              "INDEX 01 00:40:00\n");
    play(book);
    TEST_ASSERT_EQUAL_UINT32(2, aka_spoken_chapters());
    TEST_ASSERT_EQUAL_INT(0, aka_spoken_chapter_now());
    aka_spoken_chapter_t chapter;
    TEST_ASSERT_TRUE(aka_spoken_chapter_get(1, &chapter));
    TEST_ASSERT_EQUAL_STRING("Two", chapter.title);
    key(AKA_KEY_MX3, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_NEXT, 0));
    key(AKA_KEY_MX3, AKA_KEY_LONG);
    key(AKA_KEY_MX3, AKA_KEY_RELEASE);
    TEST_ASSERT_UINT32_WITHIN(100, 40000, position());
    run(5000);
    TEST_ASSERT_EQUAL_INT(1, aka_spoken_chapter_now());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_step(-1)); // restarts it
    TEST_ASSERT_UINT32_WITHIN(100, 40000, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_step(-1));
    TEST_ASSERT_UINT32_WITHIN(100, 0, position());
}

static void test_without_chapters_the_long_press_skips(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    play(book);
    TEST_ASSERT_EQUAL_UINT32(0, aka_spoken_chapters());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_step(1));
    TEST_ASSERT_UINT32_WITHIN(400, 30200, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_step(-1));
    TEST_ASSERT_UINT32_WITHIN(400, 15200, position());
}

static void test_nothing_to_skip_when_stopped(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_spoken_skip(30));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_spoken_chapter_step(1));
    TEST_ASSERT_FALSE(aka_spoken_active());
}

// ---------------- a CUE sheet played entry by entry ----------------

static void queue_entry(const char *path, uint32_t start_ms, uint32_t end_ms)
{
    aka_queue_entry_t entry = {.start_ms = start_ms, .end_ms = end_ms};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

static void test_an_entry_resumes_only_within_itself(void)
{
    char book[320];
    snprintf(book, sizeof(book), "%s", wav("Podcasts/book.wav", RATE, 90, true));
    remember(book, 50000, 90000);
    queue_entry(book, 0, 30000);
    queue_entry(book, 30000, 0);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run(500);
    TEST_ASSERT_EQUAL_INT(0, aka_queue_current()); // not skipped on
    TEST_ASSERT_UINT32_WITHIN(400, 500, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    run(300);
    remember(book, 50000, 90000);
    aka_queue_clear();
    queue_entry(book, 30000, 0); // the one it lies in
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run(300);
    TEST_ASSERT_UINT32_WITHIN(400, 15300, position()); // 45 s of the file
}

static void test_a_chapter_outside_the_entry_is_reached(void)
{
    char book[320];
    snprintf(book, sizeof(book), "%s", wav("Podcasts/book.wav", RATE, 90, true));
    text("Podcasts/book.cue", "FILE \"book.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n"
                              "TRACK 02 AUDIO\nINDEX 01 00:30:00\n"
                              "TRACK 03 AUDIO\nINDEX 01 01:00:00\n");
    queue_entry(book, 30000, 60000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run(300);
    // Two steps back with no time between them: the second counts from the
    // place the first went to.
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_step(-1));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_step(-1));
    TEST_ASSERT_UINT32_WITHIN(400, 0, position());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_spoken_chapter_go(2));
    run(300);
    TEST_ASSERT_UINT32_WITHIN(400, 60300, position());
}

// Repeating an entry plays it from its start, not its last seconds again.
static void test_an_entry_left_near_its_end_is_not_resumed_there(void)
{
    char book[320];
    snprintf(book, sizeof(book), "%s", wav("Podcasts/book.wav", RATE, 90, true));
    remember(book, 39000, 90000);
    queue_entry(book, 0, 40000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run(300);
    TEST_ASSERT_UINT32_WITHIN(400, 300, position());
}

// A task that was held up must not take the file for one that was moved.
static void test_a_late_task_still_resumes(void)
{
    char book[320];
    snprintf(book, sizeof(book), "%s", wav("Podcasts/book.wav", RATE, 60, true));
    remember(book, 20000, 60000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(book));
    fake_run(6000);
    now_ms += 6000;
    spk_engine_tick(now_ms);
    run(200);
    TEST_ASSERT_UINT32_WITHIN(400, 15200, position());
}

// ---------------- the list ----------------

static void test_the_list_shows_progress_and_what_is_new(void)
{
    char half[320]; // on_card() reuses its buffers
    snprintf(half, sizeof(half), "%s", wav("Podcasts/half.wav", RATE, 1, true));
    wav("Podcasts/unheard.wav", RATE, 1, true);
    wav("Music/song.wav", RATE, 1, true);
    (void)remove(on_card("Podcasts/book.wav"));
    (void)remove(on_card("Podcasts/gain.wav"));
    (void)remove(on_card("Podcasts/hires.wav"));
    (void)mkdir(on_card("talks"), 0775);
    text("talks/.spoken", "");
    wav("talks/marked.wav", RATE, 1, true);
    remember(half, 40000, 80000);
    spk_library_scan(root, NULL);

    TEST_ASSERT_EQUAL_UINT32(3, aka_spoken_items());
    aka_spoken_item_t item;
    char bar[12];
    TEST_ASSERT_TRUE(aka_spoken_item(0, &item));
    TEST_ASSERT_EQUAL_STRING("half", item.name);
    aka_spoken_bar(&item, bar, sizeof(bar));
    TEST_ASSERT_EQUAL_STRING("[###---]", bar);
    TEST_ASSERT_TRUE(aka_spoken_item(1, &item));
    TEST_ASSERT_EQUAL_STRING("unheard", item.name);
    aka_spoken_bar(&item, bar, sizeof(bar));
    TEST_ASSERT_EQUAL_STRING("new", bar);
    TEST_ASSERT_TRUE(aka_spoken_item(2, &item));
    TEST_ASSERT_EQUAL_STRING("marked", item.name);
}

// ---------------- the boot, beside aka_settings ----------------

// As aka_settings resumes at boot: loaded, paused, at the position it saved.
static void boot_resume(const char *path, uint32_t ms)
{
    spk_engine_hold();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(path));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    run(400);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(ms));
    run(400);
    TEST_ASSERT_UINT32_WITHIN(400, ms, position()); // left alone while held
    spk_engine_release();
    run(600);
}

static void check_paused(void)
{
    aka_session_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_info(&info));
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PAUSED, info.state);
}

static void test_at_boot_the_position_kept_here_decides(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 90, true);
    remember(book, 20000, 90000);
    boot_resume(book, 26000);
    TEST_ASSERT_UINT32_WITHIN(100, 15000, position());
    check_paused();
    // Loaded again, it does not creep back by another 5 s.
    play(book);
    TEST_ASSERT_UINT32_WITHIN(400, 15200, position());
}

static void test_at_boot_a_finished_file_is_at_its_start(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 60, true);
    remember(book, 50000, 60000);
    boot_resume(book, 50000);
    TEST_ASSERT_UINT32_WITHIN(100, 0, position());
    check_paused();
}

static void test_at_boot_a_file_not_kept_here_stays(void)
{
    const char *book = wav("Podcasts/book.wav", RATE, 60, true);
    boot_resume(book, 26000);
    TEST_ASSERT_UINT32_WITHIN(100, 26000, position());
    check_paused();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_at_boot_the_position_kept_here_decides);
    RUN_TEST(test_at_boot_a_finished_file_is_at_its_start);
    RUN_TEST(test_at_boot_a_file_not_kept_here_stays);
    RUN_TEST(test_a_spoken_file_resumes_5_s_before_where_it_was);
    RUN_TEST(test_a_file_of_another_size_starts_at_the_start);
    RUN_TEST(test_music_does_not_resume_and_is_not_remembered);
    RUN_TEST(test_saved_every_15_s_on_pause_and_on_stop);
    RUN_TEST(test_played_to_the_end_is_finished_and_starts_again);
    RUN_TEST(test_shutdown_saves_where_it_is);
    RUN_TEST(test_faster_moves_through_the_file_faster);
    RUN_TEST(test_a_change_of_speed_keeps_the_place);
    RUN_TEST(test_only_the_listed_speeds);
    RUN_TEST(test_replaygain_stays_at_every_speed);
    RUN_TEST(test_at_1_0_a_spoken_file_is_bit_exact);
    RUN_TEST(test_music_is_bit_exact_with_a_speed_set);
    RUN_TEST(test_music_joined_behind_a_book_is_not_stretched);
    RUN_TEST(test_a_higher_rate_cannot_be_stretched);
    RUN_TEST(test_a_set_speed_is_left_out_for_a_higher_rate);
    RUN_TEST(test_a_dsd_file_resumes_but_has_no_speed);
    RUN_TEST(test_skips_at_speed);
    RUN_TEST(test_the_track_keys_skip_while_a_book_plays);
    RUN_TEST(test_the_track_keys_change_tracks_for_music);
    RUN_TEST(test_chapters_of_the_file_that_plays);
    RUN_TEST(test_without_chapters_the_long_press_skips);
    RUN_TEST(test_nothing_to_skip_when_stopped);
    RUN_TEST(test_an_entry_resumes_only_within_itself);
    RUN_TEST(test_a_chapter_outside_the_entry_is_reached);
    RUN_TEST(test_an_entry_left_near_its_end_is_not_resumed_there);
    RUN_TEST(test_a_late_task_still_resumes);
    RUN_TEST(test_the_list_shows_progress_and_what_is_new);
    return UNITY_END();
}
