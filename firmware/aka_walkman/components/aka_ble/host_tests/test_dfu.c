// The update protocol (ticket 030, FR-4 and the interrupted update).
#include <stdlib.h>
#include <string.h>

#include "aka_ble_dfu.h"
#include "unity.h"

#define IMAGE_BYTES (1024 * 1024)
#define WINDOW_BYTES (32 * AKA_BLE_DFU_CHUNK_BYTES)
#define ASKED_MAX 16

static uint8_t source[IMAGE_BYTES];
static aka_ble_dfu_t dfu;
static aka_ble_dfu_code_t verdict;
static int allocations;
static int releases;
static bool no_memory;

static aka_ble_dfu_code_t accept(void *ctx, const aka_ble_dfu_start_t *start)
{
    (void)ctx;
    (void)start;
    return verdict;
}

static uint8_t *alloc_image(void *ctx, size_t bytes)
{
    (void)ctx;
    allocations++;
    return no_memory ? NULL : malloc(bytes);
}

static void release_image(void *ctx, uint8_t *image)
{
    (void)ctx;
    releases++;
    free(image);
}

static const aka_ble_dfu_port_t port = {
    .accept = accept, .alloc = alloc_image, .release = release_image};

void setUp(void)
{
    uint32_t seed = 12345;
    for (size_t i = 0; i < sizeof(source); i++) {
        seed = seed * 1103515245u + 12345u;
        source[i] = (uint8_t)(seed >> 16);
    }
    verdict = AKA_BLE_DFU_OK;
    no_memory = false;
    allocations = releases = 0;
}

void tearDown(void)
{
    aka_ble_dfu_reset(&dfu, &port);
}

static void put_u32(uint8_t *out, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
}

static size_t start_packet(uint8_t *out, uint32_t size, uint8_t sha_byte)
{
    memset(out, 0, AKA_BLE_DFU_START_BYTES);
    out[0] = AKA_BLE_DFU_OP_START;
    put_u32(out + 1, size);
    memset(out + 5, sha_byte, AKA_BLE_DFU_SHA_BYTES);
    strcpy((char *)out + 5 + AKA_BLE_DFU_SHA_BYTES, "1.2.0");
    memset(out + AKA_BLE_DFU_START_BYTES - AKA_BLE_DFU_SIG_BYTES, 0x5A, AKA_BLE_DFU_SIG_BYTES);
    return AKA_BLE_DFU_START_BYTES;
}

static size_t data_packet(uint8_t *out, uint32_t offset, uint32_t size)
{
    const uint32_t left = size - offset;
    const size_t data = left < AKA_BLE_DFU_CHUNK_BYTES ? left : AKA_BLE_DFU_CHUNK_BYTES;
    put_u32(out, offset);
    memcpy(out + AKA_BLE_DFU_DATA_HEADER_BYTES, source + offset, data);
    uint16_t crc = aka_ble_dfu_crc16(0xFFFF, out, 4);
    crc = aka_ble_dfu_crc16(crc, out + AKA_BLE_DFU_DATA_HEADER_BYTES, data);
    out[4] = (uint8_t)crc;
    out[5] = (uint8_t)(crc >> 8);
    return AKA_BLE_DFU_DATA_HEADER_BYTES + data;
}

static aka_ble_dfu_status_t control(const uint8_t *bytes, size_t len, uint32_t now, bool *install)
{
    bool unused = false;
    return aka_ble_dfu_control(&dfu, &port, bytes, len, now, install != NULL ? install : &unused);
}

static aka_ble_dfu_status_t start_image(uint32_t size, uint8_t sha_byte, uint32_t now)
{
    uint8_t packet[AKA_BLE_DFU_START_BYTES];
    return control(packet, start_packet(packet, size, sha_byte), now, NULL);
}

static aka_ble_dfu_status_t op(uint8_t code, uint32_t now, bool *install)
{
    return control(&code, 1, now, install);
}

static aka_ble_dfu_status_t chunk(uint32_t offset, uint32_t size, uint32_t now)
{
    uint8_t packet[AKA_BLE_DFU_PACKET_BYTES];
    const size_t len = data_packet(packet, offset, size);
    return aka_ble_dfu_data(&dfu, packet, len, now);
}

// ---------------- a sender and a link that loses things ----------------

static struct {
    uint32_t next;
    uint32_t acked;
    uint32_t drop_at;    // the chunk at this offset is lost once
    uint32_t corrupt_at; // the chunk at this offset is damaged once
    uint32_t asked[ASKED_MAX];
    int asks;
    int stalls;
} sender;

static void sender_reset(void)
{
    memset(&sender, 0, sizeof(sender));
    sender.drop_at = sender.corrupt_at = UINT32_MAX;
}

static void hear(aka_ble_dfu_status_t status)
{
    if (status.type == AKA_BLE_DFU_ACK) {
        sender.acked = status.offset;
        sender.next = status.offset > sender.next ? status.offset : sender.next;
    } else if (status.type == AKA_BLE_DFU_RESEND) {
        TEST_ASSERT_LESS_THAN(ASKED_MAX, sender.asks);
        sender.asked[sender.asks++] = status.offset;
        sender.acked = sender.next = status.offset;
    }
}

// Sends until `stop` bytes have arrived. Statuses arrive a window late, as on a
// real link: what is in flight still comes in after a RESEND was sent.
static void send_until(uint32_t size, uint32_t stop)
{
    aka_ble_dfu_status_t late[32];
    int waiting = 0;
    while (dfu.received < stop) {
        const bool full = sender.next >= size || sender.next - sender.acked >= WINDOW_BYTES;
        if (full && waiting == 0) { // nothing comes back: go back to the last ACK
            sender.stalls++;
            TEST_ASSERT_LESS_THAN(20, sender.stalls);
            sender.next = sender.acked;
        }
        if (!full) {
            uint8_t packet[AKA_BLE_DFU_PACKET_BYTES];
            const size_t len = data_packet(packet, sender.next, size);
            const uint32_t offset = sender.next;
            sender.next += (uint32_t)(len - AKA_BLE_DFU_DATA_HEADER_BYTES);
            if (offset == sender.drop_at) {
                sender.drop_at = UINT32_MAX;
                continue;
            }
            if (offset == sender.corrupt_at) {
                sender.corrupt_at = UINT32_MAX;
                packet[4] ^= 0xFF;
            }
            const aka_ble_dfu_status_t status = aka_ble_dfu_data(&dfu, packet, len, 0);
            if (status.type != AKA_BLE_DFU_NOTHING) {
                TEST_ASSERT_LESS_THAN(32, waiting);
                late[waiting++] = status;
            }
            if (waiting < 3 && sender.next < size) {
                continue;
            }
        }
        if (waiting > 0) {
            hear(late[0]);
            memmove(late, late + 1, (size_t)--waiting * sizeof(late[0]));
        }
    }
    for (int i = 0; i < waiting; i++) {
        hear(late[i]);
    }
}

// ---------------- the tests ----------------

static void test_crc_is_ccitt_false(void)
{
    TEST_ASSERT_EQUAL_HEX16(0x29B1, aka_ble_dfu_crc16(0xFFFF, (const uint8_t *)"123456789", 9));
}

static void test_lost_damaged_and_interrupted_chunks(void)
{
    // The 100th and the 200th chunk, counted from 1.
    const uint32_t chunk_100 = 99 * AKA_BLE_DFU_CHUNK_BYTES;
    const uint32_t chunk_200 = 199 * AKA_BLE_DFU_CHUNK_BYTES;
    sender_reset();
    sender.drop_at = chunk_100;
    sender.corrupt_at = chunk_200;
    const aka_ble_dfu_status_t ready = start_image(IMAGE_BYTES, 1, 0);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_READY, ready.type);
    TEST_ASSERT_EQUAL(0, ready.offset);

    send_until(IMAGE_BYTES, IMAGE_BYTES / 2);

    TEST_ASSERT_EQUAL(2, sender.asks);
    TEST_ASSERT_EQUAL(chunk_100, sender.asked[0]);
    TEST_ASSERT_EQUAL(chunk_200, sender.asked[1]);
    const uint32_t good = dfu.received;
    aka_ble_dfu_disconnected(&dfu, 1000);
    TEST_ASSERT_FALSE(aka_ble_dfu_tick(&dfu, &port, 1000 + AKA_BLE_DFU_TIMEOUT_MS - 1));

    const aka_ble_dfu_status_t resumed = start_image(IMAGE_BYTES, 1, 40000);

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_READY, resumed.type);
    TEST_ASSERT_EQUAL(good, resumed.offset);
    TEST_ASSERT_EQUAL(1, allocations);
    sender.next = sender.acked = resumed.offset;
    send_until(IMAGE_BYTES, IMAGE_BYTES);
    TEST_ASSERT_EQUAL(IMAGE_BYTES, sender.acked);
    TEST_ASSERT_EQUAL(100, aka_ble_dfu_percent(&dfu));

    bool install = false;
    const aka_ble_dfu_status_t finished = op(AKA_BLE_DFU_OP_FINISH, 50000, &install);

    TEST_ASSERT_TRUE(install);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_INSTALLING, finished.type);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_INSTALL, dfu.phase);
    TEST_ASSERT_EQUAL(0, memcmp(source, dfu.image, IMAGE_BYTES));
    TEST_ASSERT_EQUAL(0, sender.stalls);
}

static void test_no_resume_within_60_s_discards_the_image(void)
{
    start_image(IMAGE_BYTES, 1, 0);
    chunk(0, IMAGE_BYTES, 10);
    aka_ble_dfu_disconnected(&dfu, 500);

    TEST_ASSERT_FALSE(aka_ble_dfu_tick(&dfu, &port, 500 + AKA_BLE_DFU_TIMEOUT_MS - 1));
    TEST_ASSERT_TRUE(aka_ble_dfu_tick(&dfu, &port, 500 + AKA_BLE_DFU_TIMEOUT_MS));

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_IDLE, dfu.phase);
    TEST_ASSERT_NULL(dfu.image);
    TEST_ASSERT_EQUAL(1, releases);
    TEST_ASSERT_FALSE(aka_ble_dfu_tick(&dfu, &port, 200000));
    TEST_ASSERT_EQUAL(0, start_image(IMAGE_BYTES, 1, 200000).offset);
}

static void test_a_silent_sender_times_out_while_connected(void)
{
    start_image(1000, 1, 0);
    chunk(0, 1000, 5000);
    chunk(0, 1000, 60000); // a repeat is no progress

    TEST_ASSERT_FALSE(aka_ble_dfu_tick(&dfu, &port, 64999));
    TEST_ASSERT_TRUE(aka_ble_dfu_tick(&dfu, &port, 65000));
}

static void test_another_image_replaces_the_partial_one(void)
{
    start_image(1000, 1, 0);
    chunk(0, 1000, 1);

    const aka_ble_dfu_status_t other = start_image(1000, 2, 2);

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_READY, other.type);
    TEST_ASSERT_EQUAL(0, other.offset);
    TEST_ASSERT_EQUAL(1, releases);
}

static void test_abort_discards(void)
{
    start_image(1000, 1, 0);

    const aka_ble_dfu_status_t status = op(AKA_BLE_DFU_OP_ABORT, 1, NULL);

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_ABORTED, status.type);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_IDLE, dfu.phase);
    TEST_ASSERT_EQUAL(1, releases);
}

static void test_a_refused_start_allocates_nothing(void)
{
    verdict = AKA_BLE_DFU_NOT_NEWER;

    const aka_ble_dfu_status_t status = start_image(1000, 1, 0);

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_ERROR, status.type);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOT_NEWER, status.code);
    TEST_ASSERT_EQUAL(0, allocations);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_IDLE, dfu.phase);
}

static void test_no_memory_is_reported(void)
{
    no_memory = true;

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NO_MEMORY, start_image(1000, 1, 0).code);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_IDLE, dfu.phase);
}

static void test_finish_before_the_end_asks_for_the_rest(void)
{
    start_image(1000, 1, 0);
    chunk(0, 1000, 1);
    bool install = true;

    const aka_ble_dfu_status_t status = op(AKA_BLE_DFU_OP_FINISH, 2, &install);

    TEST_ASSERT_FALSE(install);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_RESEND, status.type);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_CHUNK_BYTES, status.offset);
}

static void test_nothing_changes_an_image_being_installed(void)
{
    start_image(100, 1, 0);
    chunk(0, 100, 1);
    bool install = false;
    op(AKA_BLE_DFU_OP_FINISH, 2, &install);

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_BUSY, op(AKA_BLE_DFU_OP_ABORT, 3, NULL).code);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_BUSY, start_image(100, 2, 4).code);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOTHING, chunk(0, 100, 5).type);
    TEST_ASSERT_FALSE(aka_ble_dfu_tick(&dfu, &port, 1000000));
    TEST_ASSERT_EQUAL(0, releases);
}

static void test_bad_writes(void)
{
    uint8_t packet[AKA_BLE_DFU_PACKET_BYTES + 1] = {0};
    bool install = false;

    TEST_ASSERT_EQUAL(AKA_BLE_DFU_BAD_COMMAND, control(packet, 0, 0, &install).code);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_BAD_COMMAND, op(AKA_BLE_DFU_OP_START, 0, NULL).code);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOT_STARTED, op(AKA_BLE_DFU_OP_FINISH, 0, NULL).code);
    // Chunks without a transfer are answered once.
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOT_STARTED, chunk(0, 1000, 0).code);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOTHING, chunk(240, 1000, 0).type);

    start_image(100, 1, 0);
    // Past the end, too short, too long: asked for again from the start.
    data_packet(packet, 0, 240);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_RESEND, aka_ble_dfu_data(&dfu, packet, 246, 0).type);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOTHING, aka_ble_dfu_data(&dfu, packet, 2, 0).type);
    TEST_ASSERT_EQUAL(AKA_BLE_DFU_NOTHING,
                      aka_ble_dfu_data(&dfu, packet, sizeof(packet), 0).offset);
    TEST_ASSERT_EQUAL(0, dfu.received);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_is_ccitt_false);
    RUN_TEST(test_lost_damaged_and_interrupted_chunks);
    RUN_TEST(test_no_resume_within_60_s_discards_the_image);
    RUN_TEST(test_a_silent_sender_times_out_while_connected);
    RUN_TEST(test_another_image_replaces_the_partial_one);
    RUN_TEST(test_abort_discards);
    RUN_TEST(test_a_refused_start_allocates_nothing);
    RUN_TEST(test_no_memory_is_reported);
    RUN_TEST(test_finish_before_the_end_asks_for_the_rest);
    RUN_TEST(test_nothing_changes_an_image_being_installed);
    RUN_TEST(test_bad_writes);
    return UNITY_END();
}
