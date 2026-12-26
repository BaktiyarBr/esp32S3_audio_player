// The generated fixtures, packed here and by tools/dop_crc.py.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "aka_dsd_priv.h"
#include "dsd_files.h"
#include "esp_rom_crc.h"
#include "unity.h"

#define CRC_WORDS 100000
#define BLOCK_FRAMES 1000

typedef void (*writer_t)(char path[DSD_PATH_MAX], const dsd_spec_t *spec);

static char path[DSD_PATH_MAX];

void setUp(void)
{
}

void tearDown(void)
{
    unlink(path);
}

// The first line that `command` prints.
static void run(const char *command, char *line, size_t len)
{
    FILE *pipe = popen(command, "r");
    TEST_ASSERT_NOT_NULL(pipe);
    line[0] = '\0';
    (void)fgets(line, (int)len, pipe);
    TEST_ASSERT_EQUAL_MESSAGE(0, pclose(pipe), command);
    line[strcspn(line, "\n")] = '\0';
}

// With the writers of the SD fixture pack, one second of a 1 kHz tone.
static void generate(const char *writer, uint32_t rate)
{
    dsd_write_bytes(path, "", 0);
    char command[1024];
    char line[64];
    snprintf(command, sizeof(command),
             "\"%s\" -B -c 'import sys; sys.path.insert(0, \"%s\"); "
             "from pathlib import Path; import fixture_dsd; "
             "fixture_dsd.%s(Path(\"%s\"), %u, 1, 1000)'",
             PYTHON, TOOLS_DIR, writer, path, (unsigned)rate);
    run(command, line, sizeof(line));
}

// The CRC of the file as the stream packs it; *total gets the frames read.
static uint32_t packed_crc(uint32_t rate, uint64_t *total)
{
    static int32_t frames[BLOCK_FRAMES * 2];
    aka_src_t *src = NULL;
    aka_dsd_stream_t *stream = NULL;
    const char *why = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_file_open(path, &src));
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_stream_open(src, &stream, &why));
    const aka_dsd_info_t *info = aka_dsd_stream_info(stream);
    TEST_ASSERT_EQUAL_UINT32(rate, info->dsd_rate);
    TEST_ASSERT_EQUAL_UINT8(2, info->channels);
    uint32_t crc = 0;
    size_t words = 0;
    size_t got = 0;
    *total = 0;
    do {
        const esp_err_t err = aka_dsd_stream_read(stream, frames, BLOCK_FRAMES, &got);
        // A truncated file ends with an error instead of an empty read.
        const bool cut_end = got == 0 && info->truncated;
        TEST_ASSERT_EQUAL(cut_end ? ESP_ERR_INVALID_SIZE : ESP_OK, err);
        const size_t left = CRC_WORDS - words;
        const size_t take = got * 2 < left ? got * 2 : left;
        crc = esp_rom_crc32_le(crc, (const uint8_t *)frames,
                               (uint32_t)(take * sizeof(*frames)));
        words += take;
        *total += got;
    } while (got > 0 && words < CRC_WORDS);
    aka_dsd_stream_close(stream);
    src->close(src);
    return crc;
}

// The tool's CRC of the file at `path` against the stream's.
static uint64_t compare(uint32_t rate)
{
    char command[1024];
    char line[64];
    char expected[64];
    snprintf(command, sizeof(command), "\"%s\" -B \"%s/dop_crc.py\" \"%s\"", PYTHON,
             TOOLS_DIR, path);
    run(command, line, sizeof(line));
    uint64_t total = 0;
    const uint32_t crc = packed_crc(rate, &total);
    snprintf(expected, sizeof(expected), "crc32_first100k=%08x", (unsigned)crc);
    TEST_ASSERT_EQUAL_STRING(expected, line);
    return total;
}

static void check(const char *writer, uint32_t rate)
{
    generate(writer, rate);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT64(CRC_WORDS / 2, compare(rate));
}

// A file cut inside its sound data: the tool and the stream stop at the same
// frame, the last one that both channels have.
static void check_truncated(writer_t write, size_t length, uint64_t frames)
{
    const dsd_spec_t spec = {.rate = AKA_DSD_RATE_64, .channels = 2, .bytes = 10000};
    write(path, &spec);
    dsd_truncate(path, length);
    TEST_ASSERT_EQUAL_UINT64(frames, compare(AKA_DSD_RATE_64));
}

static void test_truncated(void)
{
    // DSF: inside the second channel's first block, then inside the first
    // channel's second block.
    check_truncated(dsd_write_dsf, 92 + 4096 + 101, 51);
    unlink(path);
    check_truncated(dsd_write_dsf, 92 + 8192 + 101, 2048);
    unlink(path);
    check_truncated(dsd_write_dff, 4000, (4000 - 116) / 4); // data from byte 116
}

static void test_dsf64(void)
{
    check("write_dsf", AKA_DSD_RATE_64);
}

static void test_dff64(void)
{
    check("write_dff", AKA_DSD_RATE_64);
}

static void test_dsf128(void)
{
    check("write_dsf", AKA_DSD_RATE_128);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_dsf64);
    RUN_TEST(test_dff64);
    RUN_TEST(test_dsf128);
    RUN_TEST(test_truncated);
    return UNITY_END();
}
