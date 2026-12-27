#include <stdint.h>

#include "aka_msc_split.h"
#include "unity.h"

#define BUFFER_BYTES (16u * 1024u)
#define PACKET_BYTES 64u
#define PACKET_COUNTER_MAX 127u

static uint8_t buffer[BUFFER_BYTES];
static aka_msc_split_t split;

void setUp(void)
{
    split = (aka_msc_split_t){0};
}

void tearDown(void) {}

// Runs a transfer to its end and checks that every piece follows the one before
// and fits the controller. Returns the bytes reported as moved.
static uint32_t run(uint32_t bytes, uint32_t *pieces)
{
    uint8_t *data = buffer;
    uint32_t size = aka_msc_split_start(&split, buffer, bytes);
    uint32_t offset = 0;
    uint32_t total = 0;
    *pieces = 0;
    do {
        TEST_ASSERT_EQUAL_PTR(buffer + offset, data);
        TEST_ASSERT_TRUE((size + PACKET_BYTES - 1) / PACKET_BYTES <= PACKET_COUNTER_MAX);
        offset += size;
        (*pieces)++;
    } while (aka_msc_split_next(&split, size, &data, &size, &total));
    TEST_ASSERT_EQUAL_UINT32(bytes, offset);
    return total;
}

static void test_a_short_transfer_is_one_piece(void)
{
    uint32_t pieces = 0;
    TEST_ASSERT_EQUAL_UINT32(31, run(31, &pieces));
    TEST_ASSERT_EQUAL_UINT32(1, pieces);
    TEST_ASSERT_EQUAL_UINT32(4096, run(4096, &pieces));
    TEST_ASSERT_EQUAL_UINT32(1, pieces);
}

static void test_the_whole_buffer_goes_in_pieces_the_controller_can_count(void)
{
    uint32_t pieces = 0;
    TEST_ASSERT_EQUAL_UINT32(BUFFER_BYTES, run(BUFFER_BYTES, &pieces));
    TEST_ASSERT_EQUAL_UINT32(3, pieces); // 8128 + 8128 + 128
}

static void test_128_packets_are_already_two_pieces(void)
{
    uint32_t pieces = 0;
    TEST_ASSERT_EQUAL_UINT32(8192, run(8192, &pieces));
    TEST_ASSERT_EQUAL_UINT32(2, pieces);
}

static void test_a_zero_length_transfer_is_one_empty_piece(void)
{
    uint32_t pieces = 0;
    TEST_ASSERT_EQUAL_UINT32(0, run(0, &pieces));
    TEST_ASSERT_EQUAL_UINT32(1, pieces);
}

static void test_a_short_piece_ends_the_transfer(void)
{
    uint8_t *data = NULL;
    uint32_t size = aka_msc_split_start(&split, buffer, BUFFER_BYTES);
    uint32_t total = 0;
    TEST_ASSERT_TRUE(aka_msc_split_next(&split, size, &data, &size, &total));
    TEST_ASSERT_FALSE(aka_msc_split_next(&split, 100, &data, &size, &total));
    TEST_ASSERT_EQUAL_UINT32(AKA_MSC_PIECE_MAX + 100, total);
}

static void test_a_new_start_forgets_the_transfer_before_it(void)
{
    (void)aka_msc_split_start(&split, buffer, BUFFER_BYTES);
    uint32_t pieces = 0;
    TEST_ASSERT_EQUAL_UINT32(512, run(512, &pieces));
    TEST_ASSERT_EQUAL_UINT32(1, pieces);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_short_transfer_is_one_piece);
    RUN_TEST(test_the_whole_buffer_goes_in_pieces_the_controller_can_count);
    RUN_TEST(test_128_packets_are_already_two_pieces);
    RUN_TEST(test_a_zero_length_transfer_is_one_empty_piece);
    RUN_TEST(test_a_short_piece_ends_the_transfer);
    RUN_TEST(test_a_new_start_forgets_the_transfer_before_it);
    return UNITY_END();
}
