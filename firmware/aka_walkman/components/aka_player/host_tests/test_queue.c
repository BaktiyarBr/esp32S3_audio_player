// The queue: order, shuffle, repeat and the calls that change it.
#include <stdio.h>
#include <string.h>

#include "fake_player.h"
#include "host_log.h"
#include "unity.h"

#define SEED 7
#define TEN 10

static void add(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

static void add_ten(void)
{
    for (int i = 0; i < TEN; i++) {
        char name[8];
        snprintf(name, sizeof(name), "%d", i);
        add(name);
    }
}

// Plays through one round and writes the entries in the order they came.
static void round_of(char *out, int count)
{
    aka_queue_entry_t entry;
    TEST_ASSERT_TRUE(aka_player_queue_first(&entry));
    out[0] = entry.path[0];
    for (int i = 1; i < count; i++) {
        TEST_ASSERT_TRUE(aka_player_queue_next(true, &entry));
        out[i] = entry.path[0];
    }
    out[count] = '\0';
}

static void assert_next(const char *path)
{
    aka_queue_entry_t entry;
    TEST_ASSERT_TRUE(aka_player_queue_next(true, &entry));
    TEST_ASSERT_EQUAL_STRING(path, entry.path);
}

static void assert_list(const char *expected)
{
    char list[64] = "";
    aka_queue_entry_t entry;
    for (size_t i = 0; aka_queue_get(i, &entry) == ESP_OK; i++) {
        strncat(list, entry.path, sizeof(list) - strlen(list) - 1);
    }
    TEST_ASSERT_EQUAL_STRING(expected, list);
}

void setUp(void)
{
    aka_player_queue_reset();
    aka_host_log_reset();
}

void tearDown(void)
{
}

static void test_same_seed_gives_the_same_order(void)
{
    char first[TEN + 1];
    char second[TEN + 1];
    add_ten();
    aka_queue_set_shuffle(true, SEED);
    round_of(first, TEN);
    aka_player_queue_reset();
    add_ten();
    aka_queue_set_shuffle(true, SEED);
    round_of(second, TEN);

    TEST_ASSERT_EQUAL_STRING(first, second);
    TEST_ASSERT_TRUE(strcmp(first, "0123456789") != 0);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "play: shuffle seed=7\n"));
}

static void test_every_entry_plays_once_per_round(void)
{
    char order[TEN + 1];
    aka_queue_entry_t entry;
    add_ten();
    aka_queue_set_shuffle(true, SEED);
    round_of(order, TEN);
    for (char c = '0'; c <= '9'; c++) {
        TEST_ASSERT_NOT_NULL(strchr(order, c));
    }
    TEST_ASSERT_FALSE(aka_player_queue_next(true, &entry));
}

static void test_shuffle_while_playing_keeps_the_current_entry_first(void)
{
    aka_queue_entry_t entry;
    char seen[TEN + 1] = "3";
    add_ten();
    aka_player_queue_first(&entry);
    for (int i = 0; i < 3; i++) {
        aka_player_queue_next(true, &entry);
    }
    aka_queue_set_shuffle(true, SEED);
    TEST_ASSERT_EQUAL_INT(3, aka_queue_current());
    int count = 1;
    while (aka_player_queue_next(true, &entry)) {
        TEST_ASSERT_NULL(strchr(seen, entry.path[0]));
        seen[count++] = entry.path[0];
    }
    TEST_ASSERT_EQUAL_INT(TEN, count);
}

static void test_shuffle_off_goes_on_in_list_order(void)
{
    aka_queue_entry_t entry;
    add_ten();
    aka_queue_set_shuffle(true, SEED);
    aka_player_queue_first(&entry);
    aka_player_queue_next(true, &entry);
    const int current = aka_queue_current();
    aka_queue_set_shuffle(false, 0);
    TEST_ASSERT_EQUAL_INT(current, aka_queue_current());
    if (aka_player_queue_next(true, &entry)) {
        TEST_ASSERT_EQUAL_INT(current + 1, aka_queue_current());
    }
}

static void test_repeat_one_repeats_until_next_is_asked_for(void)
{
    aka_queue_entry_t entry;
    add("a");
    add("b");
    add("c");
    aka_queue_set_repeat(AKA_REPEAT_ONE);
    aka_player_queue_first(&entry);
    assert_next("a");
    assert_next("a");
    TEST_ASSERT_TRUE(aka_player_queue_next(false, &entry));
    TEST_ASSERT_EQUAL_STRING("b", entry.path);
}

static void test_repeat_all_wraps_both_ways(void)
{
    aka_queue_entry_t entry;
    add("a");
    add("b");
    add("c");
    aka_queue_set_repeat(AKA_REPEAT_ALL);
    aka_player_queue_first(&entry);
    assert_next("b");
    assert_next("c");
    assert_next("a");
    TEST_ASSERT_TRUE(aka_player_queue_prev(&entry));
    TEST_ASSERT_EQUAL_STRING("c", entry.path);
}

static void test_insert_next_and_remove(void)
{
    aka_queue_entry_t entry;
    add("a");
    add("b");
    add("c");
    aka_player_queue_first(&entry);
    aka_queue_entry_t inserted = {.path = "x"};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_insert_next(&inserted));
    assert_list("axbc");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_remove(2)); // b
    assert_list("axc");
    assert_next("x");
    assert_next("c");
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_queue_remove(3));
}

static void test_removing_the_current_entry_goes_on_with_the_following(void)
{
    aka_queue_entry_t entry;
    add("a");
    add("b");
    add("c");
    aka_player_queue_first(&entry);
    assert_next("b");
    aka_queue_remove(1);
    TEST_ASSERT_EQUAL_INT(-1, aka_queue_current());
    assert_next("c");
    TEST_ASSERT_EQUAL_INT(1, aka_queue_current());
}

static void test_insert_next_under_shuffle_plays_next(void)
{
    aka_queue_entry_t entry;
    add_ten();
    aka_queue_set_shuffle(true, SEED);
    aka_player_queue_first(&entry);
    aka_queue_entry_t inserted = {.path = "x"};
    aka_queue_insert_next(&inserted);
    assert_next("x");
}

static void test_the_queue_is_bounded(void)
{
    const aka_queue_entry_t entry = {.path = "a"};
    for (size_t i = 0; i < AKA_QUEUE_MAX; i++) {
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
    }
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NO_MEM, aka_queue_append(&entry));
    TEST_ASSERT_EQUAL_UINT32(AKA_QUEUE_MAX, aka_queue_length());
}

static void test_clear_and_label(void)
{
    add("a");
    aka_queue_clear();
    TEST_ASSERT_EQUAL_UINT32(0, aka_queue_length());
    TEST_ASSERT_EQUAL_INT(-1, aka_queue_current());

    const aka_queue_entry_t cue = {.path = "/sdcard/a.flac", .cue_track = 2};
    char name[64];
    aka_queue_label(&cue, name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("/sdcard/a.flac#2", name);
}

// A path as long as the library indexes (AKA_LIBRARY_PATH_BYTES - 1).
static void test_a_path_of_511_bytes_is_queued(void)
{
    aka_queue_entry_t entry = {0};
    aka_queue_entry_t got;
    TEST_ASSERT_TRUE(sizeof(entry.path) >= 512);
    memset(entry.path, 'p', 511);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_insert_next(&entry));
    for (size_t i = 0; i < 2; i++) {
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_get(i, &got));
        TEST_ASSERT_EQUAL_STRING(entry.path, got.path);
    }
}

static void test_a_path_of_512_bytes_is_refused(void)
{
    aka_queue_entry_t entry = {0};
    memset(entry.path, 'p', sizeof(entry.path)); // 512 bytes, no room for the end
    TEST_ASSERT_EQUAL_UINT32(512, sizeof(entry.path));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NO_MEM, aka_queue_append(&entry));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NO_MEM, aka_queue_insert_next(&entry));
    TEST_ASSERT_EQUAL_UINT32(0, aka_queue_length());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_same_seed_gives_the_same_order);
    RUN_TEST(test_every_entry_plays_once_per_round);
    RUN_TEST(test_shuffle_while_playing_keeps_the_current_entry_first);
    RUN_TEST(test_shuffle_off_goes_on_in_list_order);
    RUN_TEST(test_repeat_one_repeats_until_next_is_asked_for);
    RUN_TEST(test_repeat_all_wraps_both_ways);
    RUN_TEST(test_insert_next_and_remove);
    RUN_TEST(test_removing_the_current_entry_goes_on_with_the_following);
    RUN_TEST(test_insert_next_under_shuffle_plays_next);
    RUN_TEST(test_the_queue_is_bounded);
    RUN_TEST(test_clear_and_label);
    RUN_TEST(test_a_path_of_511_bytes_is_queued);
    RUN_TEST(test_a_path_of_512_bytes_is_refused);
    return UNITY_END();
}
