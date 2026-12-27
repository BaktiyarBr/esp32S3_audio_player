// The Bulk-Only Transport and SCSI commands against a fake pair of endpoints and
// a card of 64 sectors.
#include <string.h>

#include "aka_msc_bot.h"
#include "unity.h"

#define CARD_SECTORS 64u
#define BUFFER_SECTORS 4u

static aka_msc_bot_t bot;
static uint8_t buffer[BUFFER_SECTORS * AKA_MSC_SECTOR];
static uint8_t card[CARD_SECTORS * AKA_MSC_SECTOR];

static struct {
    uint8_t *receive; // the OUT transfer that is queued, or NULL
    uint32_t receive_bytes;
    uint8_t *send; // the IN transfer that is queued, or NULL
    uint32_t send_bytes;
    bool stalled_in;
    bool stalled_out;
    bool no_card;
    bool fail_read;
    bool fail_write;
    int ejects;
    int writes;
} usb;

static void fake_receive(void *ctx, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    TEST_ASSERT_NULL(usb.receive);
    TEST_ASSERT_FALSE(usb.stalled_out);
    usb.receive = data;
    usb.receive_bytes = bytes;
}

static void fake_send(void *ctx, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    TEST_ASSERT_NULL(usb.send);
    TEST_ASSERT_FALSE(usb.stalled_in);
    usb.send = data;
    usb.send_bytes = bytes;
}

static void fake_stall(void *ctx, bool in)
{
    (void)ctx;
    *(in ? &usb.stalled_in : &usb.stalled_out) = true;
}

static bool fake_out_idle(void *ctx)
{
    (void)ctx;
    return usb.receive == NULL && !usb.stalled_out;
}

static bool fake_present(void *ctx)
{
    (void)ctx;
    return !usb.no_card;
}

static bool fake_read(void *ctx, uint8_t *data, uint32_t lba, uint32_t count)
{
    (void)ctx;
    TEST_ASSERT_TRUE(lba + count <= CARD_SECTORS);
    memcpy(data, card + lba * AKA_MSC_SECTOR, count * AKA_MSC_SECTOR);
    return !usb.fail_read;
}

static bool fake_write(void *ctx, const uint8_t *data, uint32_t lba, uint32_t count)
{
    (void)ctx;
    TEST_ASSERT_TRUE(lba + count <= CARD_SECTORS);
    usb.writes++;
    if (!usb.fail_write) {
        memcpy(card + lba * AKA_MSC_SECTOR, data, count * AKA_MSC_SECTOR);
    }
    return !usb.fail_write;
}

static void fake_ejected(void *ctx)
{
    (void)ctx;
    usb.ejects++;
}

static const aka_msc_bot_ops_t OPS = {
    .receive = fake_receive,
    .send = fake_send,
    .stall = fake_stall,
    .out_idle = fake_out_idle,
    .present = fake_present,
    .read = fake_read,
    .write = fake_write,
    .ejected = fake_ejected,
};

void setUp(void)
{
    memset(&usb, 0, sizeof(usb));
    for (size_t i = 0; i < sizeof(card); i++) {
        card[i] = (uint8_t)(i * 7 + i / AKA_MSC_SECTOR);
    }
    aka_msc_bot_init(&bot, &OPS, NULL, buffer, sizeof(buffer), CARD_SECTORS);
    aka_msc_bot_open(&bot);
}

void tearDown(void) {}

// ---------------- the computer's side ----------------

// The computer sends `bytes` on the OUT endpoint.
static void host_out(const void *data, uint32_t bytes)
{
    TEST_ASSERT_NOT_NULL(usb.receive);
    TEST_ASSERT_TRUE(bytes <= usb.receive_bytes);
    memcpy(usb.receive, data, bytes);
    usb.receive = NULL;
    aka_msc_bot_done(&bot, false, bytes);
}

// The computer takes what is queued on the IN endpoint.
static uint32_t host_in(uint8_t *data)
{
    TEST_ASSERT_NOT_NULL(usb.send);
    const uint32_t bytes = usb.send_bytes;
    memcpy(data, usb.send, bytes);
    usb.send = NULL;
    aka_msc_bot_done(&bot, true, bytes);
    return bytes;
}

static void clear_halt(bool in)
{
    *(in ? &usb.stalled_in : &usb.stalled_out) = false;
    aka_msc_bot_halt_cleared(&bot, in);
}

static void command(const uint8_t *cb, int length, uint32_t expected, bool to_host)
{
    uint8_t cbw[AKA_MSC_CBW_BYTES] = {'U', 'S', 'B', 'C', 0x11, 0x22, 0x33, 0x44};
    for (int i = 0; i < 4; i++) {
        cbw[8 + i] = (uint8_t)(expected >> (8 * i));
    }
    cbw[12] = to_host ? 0x80 : 0;
    cbw[14] = (uint8_t)length;
    memcpy(cbw + 15, cb, (size_t)length);
    host_out(cbw, sizeof(cbw));
}

static void expect_status(int status, uint32_t residue)
{
    uint8_t csw[AKA_MSC_CSW_BYTES * 40];
    TEST_ASSERT_EQUAL_UINT32(AKA_MSC_CSW_BYTES, host_in(csw));
    TEST_ASSERT_EQUAL_MEMORY("USBS", csw, 4);
    TEST_ASSERT_EQUAL_UINT8(0x11, csw[4]);
    TEST_ASSERT_EQUAL_UINT8(0x44, csw[7]);
    const uint32_t left = csw[8] | csw[9] << 8 | (uint32_t)csw[10] << 16 | (uint32_t)csw[11] << 24;
    TEST_ASSERT_EQUAL_UINT32(residue, left);
    TEST_ASSERT_EQUAL_INT(status, csw[12]);
    if (usb.stalled_out) {
        clear_halt(false);
    }
    TEST_ASSERT_NOT_NULL(usb.receive); // ready for the next command
}

static void expect_sense(uint8_t key, uint8_t code)
{
    const uint8_t cb[6] = {0x03, 0, 0, 0, 18, 0};
    uint8_t sense[18];
    command(cb, sizeof(cb), sizeof(sense), true);
    TEST_ASSERT_EQUAL_UINT32(18, host_in(sense));
    TEST_ASSERT_EQUAL_UINT8(0x70, sense[0]);
    TEST_ASSERT_EQUAL_UINT8(key, sense[2]);
    TEST_ASSERT_EQUAL_UINT8(code, sense[12]);
    expect_status(0, 0);
}

static void rw10(uint8_t operation, uint32_t lba, uint16_t count, uint32_t expected, bool to_host)
{
    const uint8_t cb[10] = {operation,
                            0,
                            (uint8_t)(lba >> 24),
                            (uint8_t)(lba >> 16),
                            (uint8_t)(lba >> 8),
                            (uint8_t)lba,
                            0,
                            (uint8_t)(count >> 8),
                            (uint8_t)count,
                            0};
    command(cb, sizeof(cb), expected, to_host);
}

// ---------------- tests ----------------

static void test_inquiry_and_capacity(void)
{
    const uint8_t inquiry[6] = {0x12, 0, 0, 0, 36, 0};
    const uint8_t capacity[10] = {0x25};
    uint8_t answer[64];

    command(inquiry, sizeof(inquiry), 36, true);
    TEST_ASSERT_EQUAL_UINT32(36, host_in(answer));
    TEST_ASSERT_EQUAL_UINT8(0x80, answer[1]); // removable
    TEST_ASSERT_EQUAL_MEMORY("aka     walkman SD      1.0 ", answer + 8, 28);
    expect_status(0, 0);

    command(capacity, sizeof(capacity), 8, true);
    TEST_ASSERT_EQUAL_UINT32(8, host_in(answer));
    const uint8_t expected[8] = {0, 0, 0, CARD_SECTORS - 1, 0, 0, 2, 0};
    TEST_ASSERT_EQUAL_MEMORY(expected, answer, 8);
    expect_status(0, 0);
}

static void test_read_in_chunks(void)
{
    static uint8_t data[10 * AKA_MSC_SECTOR];
    uint32_t at = 0;
    rw10(0x28, 3, 10, sizeof(data), true);
    while (at < sizeof(data)) {
        at += host_in(data + at);
    }
    expect_status(0, 0);
    TEST_ASSERT_EQUAL_MEMORY(card + 3 * AKA_MSC_SECTOR, data, sizeof(data));
}

static void test_write_in_chunks_up_to_the_last_sector(void)
{
    static uint8_t data[9 * AKA_MSC_SECTOR];
    memset(data, 0xA5, sizeof(data));
    rw10(0x2A, CARD_SECTORS - 9, 9, sizeof(data), false);
    for (uint32_t at = 0; at < sizeof(data);) {
        const uint32_t bytes = usb.receive_bytes;
        host_out(data + at, bytes);
        at += bytes;
    }
    expect_status(0, 0);
    TEST_ASSERT_EQUAL_INT(3, usb.writes);
    TEST_ASSERT_EQUAL_MEMORY(data, card + (CARD_SECTORS - 9) * AKA_MSC_SECTOR, sizeof(data));
}

static void test_eject_is_told_after_the_status(void)
{
    const uint8_t eject[6] = {0x1B, 0, 0, 0, 0x02, 0};
    const uint8_t ready[6] = {0x00};
    command(eject, sizeof(eject), 0, false);
    TEST_ASSERT_EQUAL_INT(0, usb.ejects);
    expect_status(0, 0);
    TEST_ASSERT_EQUAL_INT(1, usb.ejects);
    command(ready, sizeof(ready), 0, false);
    expect_status(1, 0);
    expect_sense(0x02, 0x3A); // no medium
}

static void test_no_card(void)
{
    const uint8_t ready[6] = {0x00};
    usb.no_card = true;
    command(ready, sizeof(ready), 0, false);
    expect_status(1, 0);
    expect_sense(0x02, 0x3A);
}

static void test_unknown_command_halts_in_and_reports(void)
{
    const uint8_t unknown[10] = {0x9E};
    command(unknown, sizeof(unknown), 512, true);
    TEST_ASSERT_TRUE(usb.stalled_in);
    TEST_ASSERT_NULL(usb.send);
    clear_halt(true);
    expect_status(1, 512);
    expect_sense(0x05, 0x20);
}

static void test_short_answer_halts_in(void)
{
    const uint8_t inquiry[6] = {0x12, 0, 0, 0, 255, 0};
    uint8_t answer[64];
    command(inquiry, sizeof(inquiry), 255, true);
    TEST_ASSERT_EQUAL_UINT32(36, host_in(answer));
    TEST_ASSERT_TRUE(usb.stalled_in);
    clear_halt(true);
    expect_status(0, 255 - 36);
}

static void test_beyond_the_card(void)
{
    rw10(0x28, CARD_SECTORS - 1, 2, 1024, true);
    clear_halt(true);
    expect_status(1, 1024);
    expect_sense(0x05, 0x21);
    rw10(0x2A, 0xFFFFFFFFu, 2, 1024, false);
    TEST_ASSERT_TRUE(usb.stalled_out);
    expect_status(1, 1024);
    TEST_ASSERT_EQUAL_INT(0, usb.writes);
}

static void test_card_errors(void)
{
    usb.fail_read = true;
    rw10(0x28, 0, 1, 512, true);
    clear_halt(true);
    expect_status(1, 512);
    expect_sense(0x03, 0x11);

    usb.fail_write = true;
    rw10(0x2A, 0, 1, 512, false);
    host_out(card, 512);
    TEST_ASSERT_FALSE(usb.stalled_out); // the computer has sent everything
    expect_status(1, 512);
    expect_sense(0x03, 0x0C);
}

// With more to come the computer is stopped; with nothing left it is not.
static void test_write_error_in_the_middle_halts_out(void)
{
    static uint8_t data[BUFFER_SECTORS * AKA_MSC_SECTOR];
    usb.fail_write = true;
    rw10(0x2A, 0, 2 * BUFFER_SECTORS, 2 * sizeof(data), false);
    host_out(data, sizeof(data));
    TEST_ASSERT_TRUE(usb.stalled_out);
    expect_status(1, 2 * sizeof(data));
    expect_sense(0x03, 0x0C);
}

static void test_wrong_direction_is_a_phase_error(void)
{
    rw10(0x2A, 0, 1, 512, true); // a write that wants to receive
    clear_halt(true);
    expect_status(2, 512);
    rw10(0x28, 0, 2, 512, true); // more than the computer takes
    clear_halt(true);
    expect_status(2, 512);
    TEST_ASSERT_EQUAL_INT(0, usb.writes);
}

static void test_bad_wrapper_needs_a_reset(void)
{
    const uint8_t junk[AKA_MSC_CBW_BYTES] = {'J', 'U', 'N', 'K'};
    host_out(junk, sizeof(junk));
    TEST_ASSERT_TRUE(usb.stalled_in);
    TEST_ASSERT_TRUE(usb.stalled_out);
    clear_halt(true);
    TEST_ASSERT_TRUE(usb.stalled_in); // halted again

    aka_msc_bot_reset(&bot);
    clear_halt(true);
    clear_halt(false);
    const uint8_t ready[6] = {0x00};
    command(ready, sizeof(ready), 0, false);
    expect_status(0, 0);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_inquiry_and_capacity);
    RUN_TEST(test_read_in_chunks);
    RUN_TEST(test_write_in_chunks_up_to_the_last_sector);
    RUN_TEST(test_eject_is_told_after_the_status);
    RUN_TEST(test_no_card);
    RUN_TEST(test_unknown_command_halts_in_and_reports);
    RUN_TEST(test_short_answer_halts_in);
    RUN_TEST(test_beyond_the_card);
    RUN_TEST(test_card_errors);
    RUN_TEST(test_write_error_in_the_middle_halts_out);
    RUN_TEST(test_wrong_direction_is_a_phase_error);
    RUN_TEST(test_bad_wrapper_needs_a_reset);
    return UNITY_END();
}
