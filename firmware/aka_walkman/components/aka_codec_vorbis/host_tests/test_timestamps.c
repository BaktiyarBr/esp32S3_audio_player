// Damaged blocks, clusters and cluster timestamps in Matroska files of Vorbis
// and Opus, whose packets do not say where they belong: what a seek reports is
// what comes out, or it is an error.
#include <stdio.h>

#include "vectors_signal.h"

#define BLOCKS_MAX 64
#define CLUSTERS_MAX 16
#define CHECKED_FRAMES 700
#define TARGET_STEP 431

static uint8_t copy[64 * 1024];

typedef struct {
    const char *name;
    const uint8_t *data;
    size_t len;
    int32_t tolerance; // Opus' state after its pre-roll is close, not identical
} vector_t;

static const vector_t vectors[] = {
    {"vorbis", vorbis_mka, sizeof(vorbis_mka), 0},
    {"opus", opus_mka, sizeof(opus_mka), 1 << 21},
};

typedef struct {
    size_t id;   // of the element
    size_t data; // of its body
    size_t len;
} span_t;

typedef struct {
    span_t clusters[CLUSTERS_MAX];
    span_t times[CLUSTERS_MAX];
    span_t blocks[BLOCKS_MAX];
    size_t cluster_count;
    size_t block_count;
} layout_t;

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT(0, heap_blocks);
}

static uint64_t number(const uint8_t *data, size_t *at, bool keep_marker)
{
    const uint8_t first = data[(*at)++];
    unsigned len = 1;
    while (len < 8 && (first & (0x100 >> len)) == 0) {
        len++;
    }
    uint64_t value = keep_marker ? first : first & (0xffu >> len);
    for (unsigned i = 1; i < len; i++) {
        value = value << 8 | data[(*at)++];
    }
    return value;
}

static void walk(const vector_t *file, size_t at, size_t end, layout_t *layout)
{
    while (at < end) {
        span_t span = {.id = at};
        const uint64_t id = number(file->data, &at, true);
        span.len = (size_t)number(file->data, &at, false);
        span.data = at;
        if (span.len > end - at) {
            span.len = end - at;
        }
        if (id == 0x18538067) {
            walk(file, at, at + span.len, layout);
        } else if (id == 0x1f43b675) {
            TEST_ASSERT_TRUE(layout->cluster_count < CLUSTERS_MAX);
            layout->clusters[layout->cluster_count++] = span;
            walk(file, at, at + span.len, layout);
        } else if (id == 0xe7) {
            layout->times[layout->cluster_count - 1] = span;
        } else if (id == 0xa0) {
            walk(file, at, at + span.len, layout);
        } else if (id == 0xa3 || id == 0xa1) {
            TEST_ASSERT_TRUE(layout->block_count < BLOCKS_MAX);
            layout->blocks[layout->block_count++] = span;
        }
        at += span.len;
    }
}

// The undamaged decode, into out; returns its length.
static size_t reference(const vector_t *file, layout_t *layout)
{
    *layout = (layout_t){0};
    walk(file, 0, file->len, layout);
    TEST_ASSERT_TRUE(layout->cluster_count >= 3 && layout->block_count >= 8);
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(file->data, file->len, "mka", &frames, NULL));
    return frames;
}

// Seeks all over the damaged copy. A success has to be followed by the audio of
// the undamaged file at that place. Returns how many seeks failed.
static unsigned seeks_are_honest(const vector_t *file, size_t frames, const char *what,
                                 size_t which)
{
    unsigned failed = 0;
    for (size_t target = 0; target < frames; target += TARGET_STEP) {
        aka_codec_t *codec = NULL;
        if (aka_codec_open_src(memory(copy, file->len, true), "mka", &codec) != ESP_OK) {
            return failed + 1;
        }
        uint64_t got = 0;
        if (aka_codec_seek(codec, target, &got) != ESP_OK) {
            failed++;
        } else {
            size_t count = 0;
            const size_t room = got < frames ? frames - (size_t)got : 0;
            const size_t want = room < CHECKED_FRAMES ? room : CHECKED_FRAMES;
            aka_codec_read(codec, again, want, &count);
            for (size_t i = 0; i < count * 2; i++) {
                char where[96];
                snprintf(where, sizeof(where), "%s %s %zu target=%zu got=%llu sample=%zu",
                         file->name, what, which, target, (unsigned long long)got, i);
                TEST_ASSERT_INT32_WITHIN_MESSAGE(file->tolerance, out[2 * got + i], again[i],
                                                 where);
            }
        }
        aka_codec_close(codec);
    }
    return failed;
}

// A lost block at either end of the file leaves no gap between timestamps.
static void test_a_lost_block_is_an_error_not_a_gap(void)
{
    for (size_t v = 0; v < sizeof(vectors) / sizeof(vectors[0]); v++) {
        const vector_t *file = &vectors[v];
        layout_t layout;
        const size_t frames = reference(file, &layout);
        for (size_t b = 3; b + 1 < layout.block_count; b++) {
            memcpy(copy, file->data, file->len);
            copy[layout.blocks[b].data] = 0x82; // of a track that is not played
            size_t decoded = 0;
            char where[64];
            snprintf(where, sizeof(where), "%s block %zu", file->name, b);
            TEST_ASSERT_EQUAL_INT_MESSAGE(
                ESP_FAIL, decode(copy, file->len, "mka", &decoded, NULL), where);
            TEST_ASSERT_EQUAL_INT(ESP_OK, decode(file->data, file->len, "mka", &decoded, NULL));
            TEST_ASSERT_TRUE(seeks_are_honest(file, frames, "lost block", b) > 0);
        }
    }
}

static void test_a_wrong_cluster_timestamp_is_an_error(void)
{
    for (size_t v = 0; v < sizeof(vectors) / sizeof(vectors[0]); v++) {
        const vector_t *file = &vectors[v];
        layout_t layout;
        const size_t frames = reference(file, &layout);
        for (size_t c = 1; c < layout.cluster_count; c++) {
            const span_t *time = &layout.times[c];
            TEST_ASSERT_TRUE(time->len > 0);
            unsigned ms = 0;
            for (size_t i = 0; i < time->len; i++) {
                ms = ms << 8 | file->data[time->data + i];
            }
            const unsigned limit = time->len >= 4 ? UINT32_MAX : (1u << (8 * time->len)) - 1;
            const unsigned wrong[] = {0, ms / 2, ms - 20, ms + 20, limit};
            for (size_t w = 0; w < sizeof(wrong) / sizeof(wrong[0]); w++) {
                if (wrong[w] == ms || wrong[w] > limit) {
                    continue;
                }
                memcpy(copy, file->data, file->len);
                for (size_t i = 0; i < time->len; i++) {
                    copy[time->data + i] = (uint8_t)(wrong[w] >> (8 * (time->len - 1 - i)));
                }
                size_t decoded = 0;
                TEST_ASSERT_EQUAL_INT(ESP_FAIL,
                                      decode(copy, file->len, "mka", &decoded, NULL));
                TEST_ASSERT_EQUAL_INT(ESP_OK,
                                      decode(file->data, file->len, "mka", &decoded, NULL));
                TEST_ASSERT_TRUE(seeks_are_honest(file, frames, "timestamp", c) > 0);
            }
        }
    }
}

// A damaged id loses the whole cluster.
static void test_a_lost_cluster_is_an_error(void)
{
    for (size_t v = 0; v < sizeof(vectors) / sizeof(vectors[0]); v++) {
        const vector_t *file = &vectors[v];
        layout_t layout;
        const size_t frames = reference(file, &layout);
        for (size_t c = 1; c + 1 < layout.cluster_count; c++) {
            memcpy(copy, file->data, file->len);
            copy[layout.clusters[c].id + 3] ^= 0x01;
            size_t decoded = 0;
            TEST_ASSERT_EQUAL_INT(ESP_FAIL, decode(copy, file->len, "mka", &decoded, NULL));
            TEST_ASSERT_EQUAL_INT(ESP_OK,
                                  decode(file->data, file->len, "mka", &decoded, NULL));
            TEST_ASSERT_TRUE(seeks_are_honest(file, frames, "lost cluster", c) > 0);
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_lost_block_is_an_error_not_a_gap);
    RUN_TEST(test_a_wrong_cluster_timestamp_is_an_error);
    RUN_TEST(test_a_lost_cluster_is_an_error);
    return UNITY_END();
}
