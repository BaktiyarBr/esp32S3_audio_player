// Transfers as the board runs them: aka_msc_bot.c on aka_msc_pipe.c, a fake
// controller that takes 127 packets of 64 bytes at a time, and a card. What the
// computer writes is compared with the card byte by byte, also around resets.
#include <string.h>

#include "aka_msc_bot.h"
#include "aka_msc_pipe.h"
#include "unity.h"

#define CARD_SECTORS 128u
#define BUFFER_SECTORS 32u // 16 KB, as on the board
#define BUFFER_BYTES (BUFFER_SECTORS * AKA_MSC_SECTOR)
#define CARD_BYTES (CARD_SECTORS * AKA_MSC_SECTOR)
#define PACKET_BYTES 64u
#define WRITE_LBA 5u
#define WRITE_SECTORS 75u // two full buffers and a part
#define WRITE_BYTES (WRITE_SECTORS * AKA_MSC_SECTOR)

static aka_msc_bot_t bot;
static aka_msc_pipe_t pipe_under_test;
static uint8_t buffer[BUFFER_BYTES];
static uint8_t card[CARD_BYTES];
static uint8_t expected_card[CARD_BYTES];
static uint8_t payload[WRITE_BYTES];

// The controller: at most one piece per endpoint, [0] OUT and [1] IN.
static struct {
    uint8_t *data;
    uint32_t bytes;
    uint32_t filled; // what the computer has sent into the OUT piece
    bool armed;
} ep[2];
static bool stalled[2];

static bool fake_queue(void *ctx, bool in, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    TEST_ASSERT_FALSE_MESSAGE(ep[in].armed, "queued over an armed endpoint");
    TEST_ASSERT_TRUE(bytes <= AKA_MSC_PIECE_MAX);
    TEST_ASSERT_TRUE(data >= buffer && data + bytes <= buffer + BUFFER_BYTES);
    ep[in].data = data;
    ep[in].bytes = bytes;
    ep[in].filled = 0;
    ep[in].armed = true;
    return true;
}

static void op_receive(void *ctx, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    aka_msc_pipe_queue(&pipe_under_test, false, data, bytes);
}

static void op_send(void *ctx, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    aka_msc_pipe_queue(&pipe_under_test, true, data, bytes);
}

static void op_stall(void *ctx, bool in)
{
    (void)ctx;
    stalled[in] = true;
    ep[in].armed = false; // a stall disarms the endpoint
    aka_msc_pipe_stalled(&pipe_under_test, in);
}

static bool op_out_idle(void *ctx)
{
    (void)ctx;
    return !stalled[0] && !aka_msc_pipe_out_armed(&pipe_under_test);
}

static bool op_present(void *ctx)
{
    (void)ctx;
    return true;
}

static bool op_read(void *ctx, uint8_t *data, uint32_t lba, uint32_t count)
{
    (void)ctx;
    TEST_ASSERT_TRUE(lba + count <= CARD_SECTORS);
    memcpy(data, card + lba * AKA_MSC_SECTOR, count * AKA_MSC_SECTOR);
    return true;
}

static bool op_write(void *ctx, const uint8_t *data, uint32_t lba, uint32_t count)
{
    (void)ctx;
    TEST_ASSERT_TRUE(lba + count <= CARD_SECTORS);
    memcpy(card + lba * AKA_MSC_SECTOR, data, count * AKA_MSC_SECTOR);
    return true;
}

static void op_ejected(void *ctx)
{
    (void)ctx;
}

static const aka_msc_bot_ops_t OPS = {
    .receive = op_receive,
    .send = op_send,
    .stall = op_stall,
    .out_idle = op_out_idle,
    .present = op_present,
    .read = op_read,
    .write = op_write,
    .ejected = op_ejected,
};

// ---------------- the computer's side ----------------

// Sends `bytes` on OUT. A piece ends when it is full or with a short packet.
static void host_out(const uint8_t *data, uint32_t bytes)
{
    while (bytes > 0) {
        TEST_ASSERT_TRUE_MESSAGE(ep[0].armed, "nothing armed on OUT");
        const uint32_t room = ep[0].bytes - ep[0].filled;
        const uint32_t now = bytes < room ? bytes : room;
        memcpy(ep[0].data + ep[0].filled, data, now);
        ep[0].filled += now;
        data += now;
        bytes -= now;
        const bool short_packet = bytes == 0 && now % PACKET_BYTES != 0;
        if (ep[0].filled == ep[0].bytes || short_packet) {
            ep[0].armed = false;
            aka_msc_pipe_done(&pipe_under_test, false, ep[0].filled);
        }
    }
}

// Takes up to `bytes` from IN, piece by piece; returns what came.
static uint32_t host_in(uint8_t *data, uint32_t bytes)
{
    uint32_t taken = 0;
    while (taken < bytes && ep[1].armed) {
        const uint32_t now = ep[1].bytes;
        TEST_ASSERT_TRUE(taken + now <= bytes);
        memcpy(data + taken, ep[1].data, now);
        taken += now;
        ep[1].armed = false;
        aka_msc_pipe_done(&pipe_under_test, true, now);
    }
    return taken;
}

static void clear_halt(bool in)
{
    stalled[in] = false;
    aka_msc_bot_halt_cleared(&bot, in);
}

static void rw10(uint8_t operation, uint32_t lba, uint32_t count)
{
    uint8_t cbw[AKA_MSC_CBW_BYTES] = {'U', 'S', 'B', 'C', 1, 2, 3, 4};
    const uint32_t bytes = count * AKA_MSC_SECTOR;
    for (int i = 0; i < 4; i++) {
        cbw[8 + i] = (uint8_t)(bytes >> (8 * i));
        cbw[17 + i] = (uint8_t)(lba >> (8 * (3 - i)));
    }
    cbw[12] = operation == 0x28 ? 0x80 : 0;
    cbw[14] = 10;
    cbw[15] = operation;
    cbw[22] = (uint8_t)(count >> 8);
    cbw[23] = (uint8_t)count;
    host_out(cbw, sizeof(cbw));
}

static void expect_status(int status)
{
    uint8_t csw[AKA_MSC_CSW_BYTES];
    TEST_ASSERT_EQUAL_UINT32(sizeof(csw), host_in(csw, sizeof(csw)));
    TEST_ASSERT_EQUAL_MEMORY("USBS", csw, 4);
    TEST_ASSERT_EQUAL_INT(status, csw[12]);
    if (stalled[0]) {
        clear_halt(false);
    }
}

static void expect_card_unchanged_and_then_writable(void)
{
    TEST_ASSERT_EQUAL_MEMORY(expected_card, card, CARD_BYTES);
    rw10(0x2A, WRITE_LBA, WRITE_SECTORS);
    host_out(payload, WRITE_BYTES);
    expect_status(0);
    memcpy(expected_card + WRITE_LBA * AKA_MSC_SECTOR, payload, WRITE_BYTES);
    TEST_ASSERT_EQUAL_MEMORY(expected_card, card, CARD_BYTES);
}

// A Bulk-Only reset, with the clear-halts that the specification has follow it
// or, as a computer that leaves them out, without.
static void class_reset(bool with_clear_halt)
{
    aka_msc_pipe_class_reset(&pipe_under_test);
    aka_msc_bot_reset(&bot);
    if (with_clear_halt) {
        clear_halt(true);
        clear_halt(false);
    }
}

static void bus_reset(void)
{
    memset(ep, 0, sizeof(ep));
    memset(stalled, 0, sizeof(stalled));
    aka_msc_pipe_bus_reset(&pipe_under_test);
    aka_msc_bot_reset(&bot);
    aka_msc_bot_open(&bot);
}

void setUp(void)
{
    memset(ep, 0, sizeof(ep));
    memset(stalled, 0, sizeof(stalled));
    memset(buffer, 0, sizeof(buffer));
    for (size_t i = 0; i < CARD_BYTES; i++) {
        card[i] = (uint8_t)(i * 7 + i / AKA_MSC_SECTOR);
    }
    memcpy(expected_card, card, CARD_BYTES);
    // No two sectors or pieces alike: a piece in the wrong place shows.
    for (size_t i = 0; i < WRITE_BYTES; i++) {
        payload[i] = (uint8_t)(i * 13 + i / 251 + 1);
    }
    aka_msc_bot_init(&bot, &OPS, NULL, buffer, sizeof(buffer), CARD_SECTORS);
    aka_msc_pipe_init(&pipe_under_test, fake_queue, NULL, &bot, buffer);
    aka_msc_bot_open(&bot);
}

void tearDown(void) {}

// ---------------- tests ----------------

static void test_a_write_of_many_pieces_lands_byte_for_byte(void)
{
    rw10(0x2A, WRITE_LBA, WRITE_SECTORS);
    host_out(payload, WRITE_BYTES);
    expect_status(0);
    memcpy(expected_card + WRITE_LBA * AKA_MSC_SECTOR, payload, WRITE_BYTES);
    TEST_ASSERT_EQUAL_MEMORY(expected_card, card, CARD_BYTES);
}

static void test_a_read_of_many_pieces_returns_the_card(void)
{
    static uint8_t taken[WRITE_BYTES];
    rw10(0x28, WRITE_LBA, WRITE_SECTORS);
    TEST_ASSERT_EQUAL_UINT32(WRITE_BYTES, host_in(taken, WRITE_BYTES));
    TEST_ASSERT_EQUAL_MEMORY(card + WRITE_LBA * AKA_MSC_SECTOR, taken, WRITE_BYTES);
    expect_status(0);
}

static void reset_mid_write(uint32_t sent, bool with_clear_halt)
{
    rw10(0x2A, WRITE_LBA, WRITE_SECTORS);
    host_out(payload, sent);
    class_reset(with_clear_halt);
    expect_card_unchanged_and_then_writable();
}

static void test_class_reset_in_the_second_piece(void)
{
    reset_mid_write(AKA_MSC_PIECE_MAX + 512, true);
}

static void test_class_reset_before_the_first_byte_of_the_second_piece(void)
{
    reset_mid_write(AKA_MSC_PIECE_MAX, true);
}

static void test_class_reset_while_a_command_is_awaited(void)
{
    class_reset(true);
    expect_card_unchanged_and_then_writable();
}

static void test_class_reset_in_the_third_piece(void)
{
    reset_mid_write(2 * AKA_MSC_PIECE_MAX + 64, true);
}

static void test_class_reset_without_clear_halt_in_the_second_piece(void)
{
    reset_mid_write(AKA_MSC_PIECE_MAX + 512, false);
}

static void test_class_reset_without_clear_halt_in_the_third_piece(void)
{
    reset_mid_write(2 * AKA_MSC_PIECE_MAX + 64, false);
}

static void test_bus_reset_or_pulled_cable_in_the_second_piece(void)
{
    rw10(0x2A, WRITE_LBA, WRITE_SECTORS);
    host_out(payload, AKA_MSC_PIECE_MAX + 512);
    bus_reset();
    expect_card_unchanged_and_then_writable();
}

static void test_a_short_packet_in_the_second_piece_writes_nothing(void)
{
    rw10(0x2A, WRITE_LBA, WRITE_SECTORS);
    host_out(payload, AKA_MSC_PIECE_MAX + 100);
    expect_status(2); // phase error
    expect_card_unchanged_and_then_writable();
}

static void test_a_computer_that_stops_between_pieces_writes_nothing(void)
{
    rw10(0x2A, WRITE_LBA, WRITE_SECTORS);
    host_out(payload, AKA_MSC_PIECE_MAX);
    rw10(0x2A, WRITE_LBA, 1); // arrives where the second piece was awaited
    expect_status(2);
    expect_card_unchanged_and_then_writable();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_write_of_many_pieces_lands_byte_for_byte);
    RUN_TEST(test_a_read_of_many_pieces_returns_the_card);
    RUN_TEST(test_class_reset_in_the_second_piece);
    RUN_TEST(test_class_reset_in_the_third_piece);
    RUN_TEST(test_class_reset_before_the_first_byte_of_the_second_piece);
    RUN_TEST(test_class_reset_while_a_command_is_awaited);
    RUN_TEST(test_class_reset_without_clear_halt_in_the_second_piece);
    RUN_TEST(test_class_reset_without_clear_halt_in_the_third_piece);
    RUN_TEST(test_bus_reset_or_pulled_cable_in_the_second_piece);
    RUN_TEST(test_a_short_packet_in_the_second_piece_writes_nothing);
    RUN_TEST(test_a_computer_that_stops_between_pieces_writes_nothing);
    return UNITY_END();
}
