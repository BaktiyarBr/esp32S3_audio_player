// Damaged input through the registered decoder. Apart from test_decoder.c,
// because thousands of opens take most of the decoder tests' time.
#include "aka_codec.h"
#include "host_log.h"
#include "mem_src.h"
#include "unity.h"
#include "vectors.h"

#define MAX_FRAMES 30000
#define COPY_BYTES (32 * 1024)
#define CHANGES_PER_STREAM 700
#define READS_MAX 100

static int32_t out[MAX_FRAMES * 2];

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void) {}

#define STREAM(vector, hint) {vector, sizeof(vector), hint}

// Every few bytes of each stream one is changed in turn: whatever comes of it,
// an error or some audio, it has to come back.
static void test_damaged_streams_neither_crash_nor_hang(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
        const char *hint;
    } streams[] = {
        STREAM(alac16_m4a, "m4a"),    STREAM(alac_moov_last_m4a, "m4a"),
        STREAM(alac24_m4a, "m4a"),    STREAM(alac_noise_m4a, "m4a"),
        STREAM(alac_mono_m4a, "m4a"), STREAM(alac_3ch_m4a, "m4a"),
        STREAM(alac_8ch_m4a, "m4a"),  STREAM(aac_lc_m4a, "m4a"),
        STREAM(aac_lc_aac, "aac"),    STREAM(aac_low_m4a, "m4a"),
        STREAM(he_v1_aac, "aac"),     STREAM(he_v2_aac, "aac"),
    };
    static uint8_t copy[COPY_BYTES];
    static const uint8_t values[] = {0x00, 0xff, 0x80, 0x55};
    for (size_t s = 0; s < sizeof(streams) / sizeof(streams[0]); s++) {
        TEST_ASSERT_TRUE(streams[s].len <= sizeof(copy));
        const size_t step = streams[s].len / CHANGES_PER_STREAM + 1;
        for (size_t at = 0; at < streams[s].len; at += step) {
            memcpy(copy, streams[s].data, streams[s].len);
            copy[at] ^= values[at % sizeof(values)] | 1;
            aka_codec_t *codec = NULL;
            aka_src_t *src = memory(copy, streams[s].len, true);
            if (aka_codec_open_src(src, streams[s].hint, &codec) != ESP_OK) {
                continue;
            }
            size_t got = 1;
            for (int reads = 0; got > 0 && reads < READS_MAX; reads++) {
                if (aka_codec_read(codec, out, MAX_FRAMES, &got) != ESP_OK) {
                    break;
                }
            }
            aka_codec_close(codec);
        }
        aka_host_log_reset();
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_damaged_streams_neither_crash_nor_hang);
    return UNITY_END();
}
