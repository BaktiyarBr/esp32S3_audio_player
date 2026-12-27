// The file source: every open file reads through one shared piece of memory.
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "aka_codec.h"
#include "unity.h"

#define CHUNK (32 * 1024)
#define SIZE (3 * CHUNK + 1000) // ends inside a chunk
#define PATH_MAX_LEN 256
#define THREAD_ROUNDS 50

typedef struct {
    char path[PATH_MAX_LEN];
    unsigned seed;
    aka_src_t *src;
} file_t;

static file_t files[2];

static uint8_t byte_at(unsigned seed, size_t offset)
{
    return (uint8_t)(offset * 13 + offset / 257 + seed);
}

static void create(file_t *file, unsigned seed)
{
    const char *dir = getenv("TMPDIR");
    snprintf(file->path, sizeof(file->path), "%s/aka_src_XXXXXX", dir != NULL ? dir : "/tmp");
    const int fd = mkstemp(file->path);
    TEST_ASSERT_TRUE(fd >= 0);
    for (size_t i = 0; i < SIZE; i++) {
        const uint8_t byte = byte_at(seed, i);
        TEST_ASSERT_EQUAL(1, write(fd, &byte, 1));
    }
    TEST_ASSERT_EQUAL(0, close(fd));
    file->seed = seed;
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_file_open(file->path, &file->src));
}

void setUp(void)
{
    create(&files[0], 1);
    create(&files[1], 101);
}

void tearDown(void)
{
    for (int i = 0; i < 2; i++) {
        files[i].src->close(files[i].src);
        unlink(files[i].path);
    }
}

// `len` bytes from `offset`, or what there is. false if any of them is wrong.
// No Unity calls: threads use it too.
static bool holds(const file_t *file, size_t offset, size_t len)
{
    uint8_t buffer[4096];
    size_t got = 0;
    const size_t want = offset + len <= SIZE ? len : SIZE - offset;
    if (len > sizeof(buffer) || file->src->seek(file->src, offset) != ESP_OK
        || aka_src_read_full(file->src, buffer, len, &got) != ESP_OK || got != want) {
        return false;
    }
    for (size_t i = 0; i < got; i++) {
        if (buffer[i] != byte_at(file->seed, offset + i)) {
            return false;
        }
    }
    return true;
}

static void test_reads_across_chunks_and_to_the_end(void)
{
    for (size_t offset = 0; offset < SIZE; offset += 1021) {
        TEST_ASSERT_TRUE(holds(&files[0], offset, 1021));
    }
    TEST_ASSERT_TRUE(holds(&files[0], CHUNK - 3, 7));
    TEST_ASSERT_TRUE(holds(&files[0], 0, 100));
    TEST_ASSERT_TRUE(holds(&files[0], SIZE - 10, 100));
}

static void test_two_files_do_not_mix(void)
{
    for (size_t offset = 0; offset + 4096 < SIZE; offset += 3000) {
        TEST_ASSERT_TRUE(holds(&files[0], offset, 4096));
        TEST_ASSERT_TRUE(holds(&files[1], SIZE - 4096 - offset, 4096));
    }
}

static void *read_often(void *arg)
{
    const file_t *file = arg;
    for (int round = 0; round < THREAD_ROUNDS; round++) {
        for (size_t offset = 0; offset < SIZE; offset += 4096) {
            if (!holds(file, offset, 4096)) {
                return "wrong bytes";
            }
        }
    }
    return NULL;
}

static void test_two_tasks_read_at_once(void)
{
    pthread_t threads[2];
    for (int i = 0; i < 2; i++) {
        TEST_ASSERT_EQUAL(0, pthread_create(&threads[i], NULL, read_often, &files[i]));
    }
    for (int i = 0; i < 2; i++) {
        void *failed = NULL;
        TEST_ASSERT_EQUAL(0, pthread_join(threads[i], &failed));
        TEST_ASSERT_NULL_MESSAGE(failed, failed);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reads_across_chunks_and_to_the_end);
    RUN_TEST(test_two_files_do_not_mix);
    RUN_TEST(test_two_tasks_read_at_once);
    return UNITY_END();
}
