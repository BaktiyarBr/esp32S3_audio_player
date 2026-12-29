// The FLAC decoder, through aka_codec as the player uses it, and the frame
// decoder. Files come from a small writer here and, for the compressed
// subframes, from the flac tool that the fixture pack needs anyway.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_codec.h"
#include "aka_decode_run.h"
#include "aka_flac.h"
#include "audio_files.h"
#include "esp_heap_caps.h"
#include "flac_writer.h"
#include "unity.h"

#define SAMPLES_MAX 200000
#define ID3V1_BYTES 128
#define CHUNK_FRAMES 1000 // not a multiple of any block size
#define LIBRARY_READ_BYTES 4096 // how much dr_flac asks for at a time

unsigned heap_calls;
unsigned heap_blocks;

static flac_file_t file;
static int32_t decoded[SAMPLES_MAX * AKA_CODEC_CHANNELS_MAX];
static int32_t wanted[SAMPLES_MAX * AKA_CODEC_CHANNELS_MAX];

void setUp(void)
{
    heap_blocks = 0;
}

void tearDown(void) {}

static const char *write_file(const char *name, const uint8_t *data, size_t len)
{
    static char path[64];
    snprintf(path, sizeof(path), "%s", name);
    FILE *out = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL(len, fwrite(data, 1, len, out));
    fclose(out);
    return path;
}

static flac_spec_t spec_of(unsigned channels, unsigned bits, uint32_t samples)
{
    const flac_spec_t spec = {.channels = channels,
                              .bits = bits,
                              .rate = 44100,
                              .block = 512,
                              .samples = samples,
                              .declared = samples};
    return spec;
}

// What a decoder should hand out for the writer's file.
static void expect_samples(const flac_spec_t *spec)
{
    for (uint32_t i = 0; i < spec->samples; i++) {
        wanted[2 * i] = flac_sample(spec, 0, i);
        wanted[2 * i + 1] = flac_sample(spec, spec->channels > 1 ? 1 : 0, i);
    }
}

// Reads to the end in small pieces; returns the frames and the last result.
static size_t drain(aka_codec_t *codec, esp_err_t *err)
{
    size_t total = 0;
    size_t got = 0;
    do {
        TEST_ASSERT_TRUE(total + CHUNK_FRAMES <= SAMPLES_MAX);
        *err = aka_codec_read(codec, decoded + 2 * total, CHUNK_FRAMES, &got);
        total += got;
    } while (*err == ESP_OK && got > 0);
    return total;
}

static esp_err_t decode_path(const char *path, size_t *frames)
{
    aka_codec_t *codec = NULL;
    *frames = 0;
    esp_err_t err = aka_codec_open(path, &codec);
    if (err == ESP_OK) {
        *frames = drain(codec, &err);
        aka_codec_close(codec);
    }
    return err;
}

static esp_err_t decode_bytes(const uint8_t *data, size_t len, size_t *frames)
{
    return decode_path(write_file("bytes.flac", data, len), frames);
}

static void test_valid_header_is_recognised_by_extension_and_magic(void)
{
    const flac_spec_t spec = spec_of(2, 16, 2000);
    flac_write(&file, &spec);
    const char *names[] = {"a.flac", "A.FLAC", "no_extension", "misnamed.wav"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        aka_codec_t *codec = NULL;
        const char *path = write_file(names[i], file.data, file.len);
        TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(path, &codec));
        const aka_codec_info_t *info = aka_codec_info(codec);
        TEST_ASSERT_EQUAL(44100, info->sample_rate);
        TEST_ASSERT_EQUAL(16, info->bit_depth);
        TEST_ASSERT_EQUAL(2, info->channels);
        TEST_ASSERT_EQUAL(2000, info->total_frames);
        aka_codec_close(codec);
    }
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_bad_input_returns_an_error(void)
{
    size_t frames = 0;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, decode_bytes(file.data, 0, &frames));

    static uint8_t noise[4096];
    for (size_t i = 0; i < sizeof(noise); i++) {
        noise[i] = (uint8_t)(i * 197 + 11);
    }
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, decode_bytes(noise, sizeof(noise), &frames));
    memcpy(noise, "fLaC", 4);
    TEST_ASSERT_NOT_EQUAL(ESP_OK, decode_bytes(noise, sizeof(noise), &frames));
    TEST_ASSERT_EQUAL(0, frames);
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_header_cut_short_is_truncated(void)
{
    const flac_spec_t spec = spec_of(2, 16, 100);
    flac_write(&file, &spec);
    const size_t cuts[] = {1, 3, 4, 6, file.header_len / 2, file.header_len - 1};
    for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
        size_t frames = 0;
        TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, decode_bytes(file.data, cuts[i], &frames));
    }
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void check_bit_exact(unsigned channels, unsigned bits)
{
    const flac_spec_t spec = spec_of(channels, bits, 5000);
    flac_write(&file, &spec);
    expect_samples(&spec);
    size_t frames = 0;
    TEST_ASSERT_EQUAL(ESP_OK, decode_bytes(file.data, file.len, &frames));
    TEST_ASSERT_EQUAL(spec.samples, frames);
    TEST_ASSERT_EQUAL_INT32_ARRAY(wanted, decoded, 2 * spec.samples);
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_stereo_is_bit_exact_at_any_depth(void)
{
    check_bit_exact(2, 16);
    check_bit_exact(2, 24);
    check_bit_exact(2, 32);
}

static void test_mono_is_duplicated_to_both_channels(void)
{
    check_bit_exact(1, 24);
}

static void test_more_than_two_channels_keeps_the_first_two(void)
{
    check_bit_exact(6, 16);
}

static void test_cut_stream_decodes_up_to_the_cut(void)
{
    flac_spec_t spec = spec_of(2, 16, 8000);
    flac_write(&file, &spec);
    expect_samples(&spec);
    size_t frames = 0;
    // Inside a frame, at a frame boundary, inside a frame header.
    const size_t cuts[] = {file.len * 2 / 5, file.frame_at[6], file.frame_at[6] + 3};
    for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, decode_bytes(file.data, cuts[i], &frames));
        TEST_ASSERT_TRUE(frames > 0 && frames < spec.samples);
        TEST_ASSERT_EQUAL(0, frames % spec.block);
        TEST_ASSERT_EQUAL_INT32_ARRAY(wanted, decoded, 2 * frames);
    }
    // Without a declared length only a cut inside a frame can be seen.
    spec.declared = 0;
    flac_write(&file, &spec);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, decode_bytes(file.data, file.frame_at[6] + 3, &frames));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, decode_bytes(file.data, file.len - 100, &frames));
    TEST_ASSERT_EQUAL(ESP_OK, decode_bytes(file.data, file.len, &frames));
    TEST_ASSERT_EQUAL(spec.samples, frames);
}

static void test_damaged_frame_is_an_error(void)
{
    const flac_spec_t spec = spec_of(2, 16, 16000);
    flac_write(&file, &spec);
    expect_samples(&spec);
    // In the samples of the fourth frame, then in its header.
    const size_t places[] = {file.frame_at[3] + 100, file.frame_at[3] + 4};
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        flac_write(&file, &spec);
        file.data[places[i]] ^= 0x5a;
        size_t frames = 0;
        TEST_ASSERT_EQUAL(ESP_FAIL, decode_bytes(file.data, file.len, &frames));
        TEST_ASSERT_EQUAL(3 * spec.block, frames);
        TEST_ASSERT_EQUAL_INT32_ARRAY(wanted, decoded, 2 * frames);
    }
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

// The library reads ahead, so it has the whole end of the file in memory long
// before it gets there. Damage there is still damage and not a cut.
static void test_damage_near_the_end_is_not_a_cut(void)
{
    // Subframe type 2 is reserved; a wrong header fails its CRC-8.
    const struct {
        size_t offset;
        uint8_t value;
    } damages[] = {{FLAC_WRITER_FRAME_HEADER_BYTES, 0x04},
                   {4, 0x7f},
                   {0, 0x00},
                   {0, 'T'},
                   {0, 'A'}}; // as a tag would start
    flac_spec_t spec = spec_of(2, 16, 6 * 128);
    spec.block = 128;
    for (int declared = 0; declared < 2; declared++) {
        spec.declared = declared ? spec.samples : 0;
        for (size_t i = 0; i < sizeof(damages) / sizeof(damages[0]); i++) {
            flac_write(&file, &spec);
            TEST_ASSERT_TRUE(file.len < LIBRARY_READ_BYTES); // all of it in one read
            const size_t last = file.frames - 1;
            file.data[file.frame_at[last] + damages[i].offset] = damages[i].value;
            size_t frames = 0;
            TEST_ASSERT_EQUAL(ESP_FAIL, decode_bytes(file.data, file.len, &frames));
            TEST_ASSERT_EQUAL(last * spec.block, frames);
        }
    }
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_a_tag_behind_the_audio_is_not_damage(void)
{
    // The last piece read ends inside a frame's worth of samples, so the end is
    // met in the middle of a read and asked for again after it.
    flac_spec_t spec = spec_of(2, 16, 2500);
    spec.declared = 0;
    const char *tags[] = {"TAG", "APETAGEX"};
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        flac_write(&file, &spec);
        memset(file.data + file.len, 0, ID3V1_BYTES);
        memcpy(file.data + file.len, tags[i], strlen(tags[i]));
        size_t frames = 0;
        TEST_ASSERT_EQUAL(ESP_OK, decode_bytes(file.data, file.len + ID3V1_BYTES, &frames));
        TEST_ASSERT_EQUAL(spec.samples, frames);
    }
}

static int64_t known_size;

static int64_t size_of_stream(aka_src_t *src)
{
    (void)src;
    return known_size;
}

// A download, say: the length is known from the start, but there is no going back.
static void test_stream_of_known_size_with_metadata_decodes(void)
{
    flac_spec_t spec = spec_of(2, 16, 3000);
    spec.padding = 300;
    flac_write(&file, &spec);
    expect_samples(&spec);
    static blob_t blob;
    blob.len = 0;
    put(&blob, file.data, file.len);
    aka_src_t *stream = stream_of(&blob);
    known_size = (int64_t)blob.len;
    stream->size = size_of_stream;
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open_src(stream, "flac", &codec));
    esp_err_t err = ESP_FAIL;
    TEST_ASSERT_EQUAL(spec.samples, drain(codec, &err));
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL_INT32_ARRAY(wanted, decoded, 2 * spec.samples);
    aka_codec_close(codec);
    TEST_ASSERT_EQUAL(0, streams_open());
}

static esp_err_t seek_in(const uint8_t *data, size_t len, uint64_t frame)
{
    aka_codec_t *codec = NULL;
    const char *path = write_file("seek.flac", data, len);
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(path, &codec));
    uint64_t got = 0;
    const esp_err_t err = aka_codec_seek(codec, frame, &got);
    aka_codec_close(codec);
    return err;
}

static void test_failed_seek_tells_damage_from_a_cut(void)
{
    const flac_spec_t spec = spec_of(2, 16, 16000);
    const uint64_t target = 5 * 512 + 10;
    flac_write(&file, &spec);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, seek_in(file.data, file.frame_at[3] + 100, target));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, seek_in(file.data, file.frame_at[3], target));
    file.data[file.frame_at[5] + FLAC_WRITER_FRAME_HEADER_BYTES] = 0x04; // reserved subframe type
    TEST_ASSERT_EQUAL(ESP_FAIL, seek_in(file.data, file.len, target));
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

// The library's seek steps over a frame with a wrong checksum and would answer
// with the audio behind it.
static void test_seek_into_a_damaged_frame_is_an_error(void)
{
    // A sample, which only the frame's CRC-16 covers, and the frame number.
    const size_t places[] = {100, 4};
    const size_t damaged[] = {1, 8, 14, 15}; // 15 is the last frame
    flac_spec_t spec = spec_of(2, 16, 16 * 512);
    for (int declared = 0; declared < 2; declared++) {
        spec.declared = declared ? spec.samples : 0;
        for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
            for (size_t j = 0; j < sizeof(places) / sizeof(places[0]); j++) {
                flac_write(&file, &spec);
                file.data[file.frame_at[damaged[i]] + places[j]] ^= 0x5a;
                const uint64_t target = damaged[i] * spec.block + 88;
                TEST_ASSERT_EQUAL(ESP_FAIL, seek_in(file.data, file.len, target));
            }
        }
        // Read through, the last frame's wrong checksum is not a cut either.
        flac_write(&file, &spec);
        file.data[file.frame_at[15] + 100] ^= 0x5a;
        size_t frames = 0;
        TEST_ASSERT_EQUAL(ESP_FAIL, decode_bytes(file.data, file.len, &frames));
        TEST_ASSERT_EQUAL(15 * spec.block, frames);
    }
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

// A file whose next read can be made to fail once, as a card may.
typedef struct {
    aka_src_t base;
    aka_src_t *file;
    bool fail_next;
} flaky_t;

static int flaky_read(aka_src_t *src, void *buffer, size_t len)
{
    flaky_t *flaky = (flaky_t *)src;
    if (flaky->fail_next) {
        flaky->fail_next = false;
        return -1;
    }
    return flaky->file->read(flaky->file, buffer, len);
}

static esp_err_t flaky_seek(aka_src_t *src, uint64_t offset)
{
    aka_src_t *inner = ((flaky_t *)src)->file;
    return inner->seek(inner, offset);
}

static uint64_t flaky_tell(aka_src_t *src)
{
    aka_src_t *inner = ((flaky_t *)src)->file;
    return inner->tell(inner);
}

static int64_t flaky_size(aka_src_t *src)
{
    aka_src_t *inner = ((flaky_t *)src)->file;
    return inner->size(inner);
}

static void flaky_close(aka_src_t *src)
{
    aka_src_t *inner = ((flaky_t *)src)->file;
    inner->close(inner);
}

static void test_a_read_error_is_forgotten_after_a_seek(void)
{
    static flaky_t flaky = {.base = {.read = flaky_read,
                                     .seek = flaky_seek,
                                     .tell = flaky_tell,
                                     .size = flaky_size,
                                     .close = flaky_close,
                                     .seekable = true}};
    flac_spec_t spec = spec_of(2, 16, 16000);
    spec.declared = 0; // the end is then found by reading
    flac_write(&file, &spec);
    TEST_ASSERT_EQUAL(
        ESP_OK, aka_src_file_open(write_file("flaky.flac", file.data, file.len), &flaky.file));
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open_src(&flaky.base, "flac", &codec));
    flaky.fail_next = true;
    esp_err_t err = ESP_OK;
    drain(codec, &err);
    TEST_ASSERT_EQUAL(ESP_FAIL, err);
    uint64_t got = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_seek(codec, 0, &got));
    TEST_ASSERT_EQUAL(spec.samples, drain(codec, &err));
    TEST_ASSERT_EQUAL(ESP_OK, err);
    aka_codec_close(codec);
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_stream_that_cannot_seek_decodes(void)
{
    const flac_spec_t spec = spec_of(2, 16, 3000);
    flac_write(&file, &spec);
    expect_samples(&spec);
    static blob_t blob;
    blob.len = 0;
    put(&blob, file.data, file.len);
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open_src(stream_of(&blob), "audio/flac", &codec));
    uint64_t got = 0;
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 100, &got));
    esp_err_t err = ESP_FAIL;
    TEST_ASSERT_EQUAL(spec.samples, drain(codec, &err));
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL_INT32_ARRAY(wanted, decoded, 2 * spec.samples);
    aka_codec_close(codec);
    TEST_ASSERT_EQUAL(0, streams_open());
}

static void test_nothing_is_allocated_after_open(void)
{
    const flac_spec_t spec = spec_of(6, 16, 5000);
    flac_write(&file, &spec);
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(write_file("six.flac", file.data, file.len), &codec));
    const unsigned at_open = heap_calls;
    esp_err_t err = ESP_FAIL;
    drain(codec, &err);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(at_open, heap_calls);
    aka_codec_close(codec);
}

#define SONG_SAMPLES 150000

// Two tones and a little noise, so that the encoder predicts and decorrelates.
static int32_t song_sample(unsigned channel, uint32_t index, unsigned bits)
{
    const int32_t full = 1 << (bits - 1);
    const uint32_t period = channel == 0 ? 441 : 294;
    const int32_t ramp = (int32_t)(index % period) - (int32_t)(period / 2);
    const int32_t noise = (int32_t)((index * 2654435761u >> 20) % 64) - 32;
    return ramp * (full / 512) + noise * (channel + 1);
}

// Encodes a song with the flac tool; wanted[] gets what it holds.
static const char *encode_song(unsigned bits, const char *options)
{
    static uint8_t wav[44 + SONG_SAMPLES * 2 * 3];
    static blob_t head;
    const size_t bytes = SONG_SAMPLES * 2 * (bits / 8);
    head.len = 0;
    make_wav(&head, 2, 44100, (int)bits, wav, 0);
    memcpy(wav, head.data, head.len);
    for (int i = 0; i < 4; i++) { // the two sizes, which make_wav left empty
        wav[4 + i] = (uint8_t)((head.len - 8 + bytes) >> (8 * i));
        wav[head.len - 4 + i] = (uint8_t)(bytes >> (8 * i));
    }
    uint8_t *out = wav + head.len;
    for (uint32_t i = 0; i < SONG_SAMPLES; i++) {
        for (unsigned channel = 0; channel < 2; channel++) {
            const uint32_t sample = (uint32_t)song_sample(channel, i, bits);
            wanted[2 * i + channel] = (int32_t)(sample << (32 - bits));
            for (unsigned byte = 0; byte < bits / 8; byte++) {
                *out++ = (uint8_t)(sample >> (8 * byte));
            }
        }
    }
    write_file("song.wav", wav, head.len + bytes);
    char command[160];
    snprintf(command, sizeof(command), "flac --silent --force %s -o song.flac song.wav", options);
    TEST_ASSERT_EQUAL_MESSAGE(0, system(command), "the flac tool is needed");
    return "song.flac";
}

static void check_seeks(const char *path)
{
    const uint64_t targets[] = {
        100000,           0,    1, 4095, 4096, 4097, 8192, 77777, 3, SONG_SAMPLES - 1, SONG_SAMPLES,
        SONG_SAMPLES + 5, 50000};
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        aka_codec_t *codec = NULL;
        TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(path, &codec));
        uint64_t got = 0;
        TEST_ASSERT_EQUAL(ESP_OK, aka_codec_seek(codec, targets[i], &got));
        const size_t at = targets[i] < SONG_SAMPLES ? (size_t)targets[i] : SONG_SAMPLES;
        TEST_ASSERT_EQUAL(at, got);
        esp_err_t err = ESP_FAIL;
        TEST_ASSERT_EQUAL(SONG_SAMPLES - at, drain(codec, &err));
        TEST_ASSERT_EQUAL(ESP_OK, err);
        if (at < SONG_SAMPLES) {
            TEST_ASSERT_EQUAL_INT32_ARRAY(wanted + 2 * at, decoded, 2 * (SONG_SAMPLES - at));
        }
        aka_codec_close(codec);
    }
    // Back and forth on one open file, in the middle of a frame.
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(path, &codec));
    size_t got_frames = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_read(codec, decoded, CHUNK_FRAMES, &got_frames));
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        if (targets[i] >= SONG_SAMPLES - CHUNK_FRAMES) {
            continue;
        }
        uint64_t got = 0;
        TEST_ASSERT_EQUAL(ESP_OK, aka_codec_seek(codec, targets[i], &got));
        TEST_ASSERT_EQUAL(ESP_OK, aka_codec_read(codec, decoded, CHUNK_FRAMES, &got_frames));
        TEST_ASSERT_EQUAL(CHUNK_FRAMES, got_frames);
        TEST_ASSERT_EQUAL_INT32_ARRAY(wanted + 2 * targets[i], decoded, 2 * CHUNK_FRAMES);
    }
    aka_codec_close(codec);
}

static void check_song(unsigned bits, const char *options)
{
    const char *path = encode_song(bits, options);
    size_t frames = 0;
    TEST_ASSERT_EQUAL(ESP_OK, decode_path(path, &frames));
    TEST_ASSERT_EQUAL(SONG_SAMPLES, frames);
    TEST_ASSERT_EQUAL_INT32_ARRAY(wanted, decoded, 2 * SONG_SAMPLES);
    check_seeks(path);
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_compressed_file_seeks_with_a_seektable(void)
{
    check_song(16, "--seekpoint=1s");
}

static void test_compressed_file_seeks_without_a_seektable(void)
{
    check_song(24, "--no-seektable --no-padding");
}

// Sets the total of STREAMINFO to "unknown", as an encoder writing to a pipe does.
static void forget_length(const char *path)
{
    // The 36 bits after "fLaC", the block header and 108 bits of STREAMINFO.
    const long at = 4 + 4 + 13;
    FILE *stream = fopen(path, "r+b");
    TEST_ASSERT_NOT_NULL(stream);
    uint8_t bytes[5];
    TEST_ASSERT_EQUAL(0, fseek(stream, at, SEEK_SET));
    TEST_ASSERT_EQUAL(sizeof(bytes), fread(bytes, 1, sizeof(bytes), stream));
    bytes[0] &= 0xf0;
    memset(bytes + 1, 0, sizeof(bytes) - 1);
    TEST_ASSERT_EQUAL(0, fseek(stream, at, SEEK_SET));
    TEST_ASSERT_EQUAL(sizeof(bytes), fwrite(bytes, 1, sizeof(bytes), stream));
    fclose(stream);
}

static void test_compressed_file_seeks_without_a_length(void)
{
    const char *path = encode_song(16, "--no-seektable --no-padding");
    forget_length(path);
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(path, &codec));
    TEST_ASSERT_EQUAL(0, aka_codec_info(codec)->total_frames);
    aka_codec_close(codec);
    check_seeks(path);
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

static void test_decode_command_reports_a_cut_file(void)
{
    const flac_spec_t spec = spec_of(2, 16, 8000);
    flac_write(&file, &spec);
    static int32_t buffer[AKA_DECODE_BUFFER_FRAMES * AKA_CODEC_CHANNELS_MAX];
    aka_decode_result_t result;
    const char *path = write_file("cut.flac", file.data, file.len * 2 / 5);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE,
                      aka_decode_run(path, AKA_DECODE_NO_SEEK, buffer, NULL, &result));
}

static void test_frame_decoder_takes_one_frame_at_a_time(void)
{
    const flac_spec_t spec = spec_of(2, 24, 3000);
    flac_write(&file, &spec);
    expect_samples(&spec);
    aka_flac_frames_t *frames = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_flac_frames_open(file.data, file.header_len, &frames));
    aka_codec_info_t info;
    aka_flac_frames_info(frames, &info);
    TEST_ASSERT_EQUAL(24, info.bit_depth);
    TEST_ASSERT_EQUAL(2, info.channels);

    const size_t order[] = {0, 1, 5, 2, 2}; // skipped, gone back, repeated
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        const size_t n = order[i];
        TEST_ASSERT_EQUAL(ESP_OK, aka_flac_frames_decode(frames, file.data + file.frame_at[n],
                                                         file.frame_at[n + 1] - file.frame_at[n]));
        size_t total = 0;
        size_t got = 0;
        while ((got = aka_flac_frames_read(frames, decoded + 2 * total, 100)) > 0) {
            total += got;
        }
        const size_t count = n + 1 < file.frames ? spec.block : spec.samples % spec.block;
        TEST_ASSERT_EQUAL(count, total);
        TEST_ASSERT_EQUAL_INT32_ARRAY(wanted + 2 * n * spec.block, decoded, 2 * count);
    }

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE,
                      aka_flac_frames_decode(frames, file.data + file.frame_at[1], 200));
    TEST_ASSERT_EQUAL(0, aka_flac_frames_read(frames, decoded, 100));
    file.data[file.frame_at[1] + FLAC_WRITER_FRAME_HEADER_BYTES] = 0x04; // reserved subframe type
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_flac_frames_decode(frames, file.data + file.frame_at[1],
                                                       file.frame_at[2] - file.frame_at[1]));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_flac_frames_decode(frames, file.data, 4));
    aka_flac_frames_close(frames);
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_flac_frames_open(file.data, 10, &frames));
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

// Every way of damaging a file must end in a result, not in a crash or a loop.
static void test_damaged_files_never_crash(void)
{
    const flac_spec_t spec = spec_of(2, 16, 3000);
    flac_write(&file, &spec);
    static uint8_t copy[32 * 1024];
    TEST_ASSERT_TRUE(file.len <= sizeof(copy));
    uint32_t random = 1;
    for (int round = 0; round < 300; round++) {
        memcpy(copy, file.data, file.len);
        random = random * 1103515245u + 12345u;
        // Mostly the headers, which decide sizes and positions.
        const size_t range = round % 2 ? 80 : file.len;
        copy[random % range] ^= (uint8_t)(1u << (random >> 16) % 8);
        random = random * 1103515245u + 12345u;
        copy[random % range] = (uint8_t)(random >> 24);
        const char *path = write_file("fuzz.flac", copy, file.len);
        aka_codec_t *codec = NULL;
        if (aka_codec_open(path, &codec) != ESP_OK) {
            continue;
        }
        uint64_t at = 0;
        size_t got = 0;
        aka_codec_seek(codec, random % spec.samples, &at);
        for (int read = 0; read < 20; read++) {
            if (aka_codec_read(codec, decoded, CHUNK_FRAMES, &got) != ESP_OK || got == 0) {
                break;
            }
        }
        aka_codec_close(codec);
    }
    TEST_ASSERT_EQUAL(0, heap_blocks);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_valid_header_is_recognised_by_extension_and_magic);
    RUN_TEST(test_bad_input_returns_an_error);
    RUN_TEST(test_header_cut_short_is_truncated);
    RUN_TEST(test_stereo_is_bit_exact_at_any_depth);
    RUN_TEST(test_mono_is_duplicated_to_both_channels);
    RUN_TEST(test_more_than_two_channels_keeps_the_first_two);
    RUN_TEST(test_cut_stream_decodes_up_to_the_cut);
    RUN_TEST(test_damaged_frame_is_an_error);
    RUN_TEST(test_damage_near_the_end_is_not_a_cut);
    RUN_TEST(test_a_tag_behind_the_audio_is_not_damage);
    RUN_TEST(test_stream_of_known_size_with_metadata_decodes);
    RUN_TEST(test_failed_seek_tells_damage_from_a_cut);
    RUN_TEST(test_seek_into_a_damaged_frame_is_an_error);
    RUN_TEST(test_a_read_error_is_forgotten_after_a_seek);
    RUN_TEST(test_stream_that_cannot_seek_decodes);
    RUN_TEST(test_nothing_is_allocated_after_open);
    RUN_TEST(test_compressed_file_seeks_with_a_seektable);
    RUN_TEST(test_compressed_file_seeks_without_a_seektable);
    RUN_TEST(test_compressed_file_seeks_without_a_length);
    RUN_TEST(test_decode_command_reports_a_cut_file);
    RUN_TEST(test_frame_decoder_takes_one_frame_at_a_time);
    RUN_TEST(test_damaged_files_never_crash);
    return UNITY_END();
}
