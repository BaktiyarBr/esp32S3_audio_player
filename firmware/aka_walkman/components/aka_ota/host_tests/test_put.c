// `ota put` (test builds): what it receives, checks, refuses and removes.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_ota_put.h"
#include "unity.h"

#define DIR "update"
#define DATA_BYTES (3 * AKA_OTA_PUT_PIECE + 100)

static uint8_t data[DATA_BYTES];
static uint8_t buffer[AKA_OTA_PUT_PIECE];

static struct {
    uint32_t sent;
    uint32_t stop_at; // the sender stops here
    int readies;
    int drains;
} sender;

static int link_read(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    if (sender.sent >= sender.stop_at) {
        return 0;
    }
    // Uneven pieces, as from a UART.
    size_t n = len < 1000 ? len : 1000;
    n = sender.sent + n > sender.stop_at ? sender.stop_at - sender.sent : n;
    memcpy(out, data + sender.sent, n);
    sender.sent += (uint32_t)n;
    return (int)n;
}

static void link_ready(void *ctx, uint32_t received)
{
    (void)ctx;
    TEST_ASSERT_EQUAL_UINT32(sender.sent, received);
    sender.readies++;
}

static void link_drain(void *ctx)
{
    (void)ctx;
    sender.drains++;
}

static const aka_ota_put_link_t LINK = {
    .read = link_read, .ready = link_ready, .drain = link_drain};

static aka_ota_put_request_t request(const char *name, uint32_t bytes)
{
    memset(&sender, 0, sizeof(sender));
    sender.stop_at = bytes;
    return (aka_ota_put_request_t){.name = name, .bytes = bytes,
                                   .crc = aka_ota_put_crc(0, data, bytes), .buffer = buffer};
}

static aka_ota_put_result_t put(const aka_ota_put_request_t *what)
{
    return aka_ota_put_receive(DIR, what, &LINK);
}

static aka_ota_put_result_t stat_of(const char *name, uint32_t *bytes, uint32_t *crc)
{
    return aka_ota_put_stat(DIR, name, buffer, bytes, crc);
}

static bool exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static void write_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fputs(text, file);
    fclose(file);
}

void setUp(void)
{
    (void)remove(DIR "/aka_walkman.bin");
    (void)remove(DIR "/aka_walkman.sig");
    (void)remove(DIR "/aka_walkman.bin.done");
    for (size_t i = 0; i < sizeof(data); i++) {
        data[i] = (uint8_t)(i * 31 + i / 253);
    }
}

void tearDown(void) {}

static void crc_is_zlibs(void)
{
    // zlib.crc32(b"123456789")
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, aka_ota_put_crc(0, "123456789", 9));
    const uint32_t first = aka_ota_put_crc(0, "1234", 4);
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, aka_ota_put_crc(first, "56789", 5));
}

static void a_file_arrives_whole(void)
{
    const aka_ota_put_request_t what = request("bin", DATA_BYTES);
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_OK, put(&what));
    TEST_ASSERT_EQUAL_INT(4, sender.readies);
    TEST_ASSERT_EQUAL_INT(0, sender.drains);
    uint32_t bytes = 0;
    uint32_t crc = 0;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_OK, stat_of("bin", &bytes, &crc));
    TEST_ASSERT_EQUAL_UINT32(DATA_BYTES, bytes);
    TEST_ASSERT_EQUAL_HEX32(what.crc, crc);
}

static void a_file_it_did_not_create_stays(void)
{
    write_file(DIR "/aka_walkman.bin", "somebody's");
    aka_ota_put_request_t what = request("bin", 500);
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_NOT_OURS, put(&what));
    what.has_old_crc = true;
    what.old_crc = 0x12345678;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_NOT_OURS, put(&what));
    TEST_ASSERT_EQUAL_UINT32(0, sender.sent); // nothing was asked for
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_NOT_OURS,
                          aka_ota_put_remove(DIR, "bin", 0x12345678, buffer));
    TEST_ASSERT_TRUE(exists(DIR "/aka_walkman.bin"));

    what.old_crc = aka_ota_put_crc(0, "somebody's", 10); // now it is named
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_OK, put(&what));
}

static void broken_transfers_leave_nothing(void)
{
    aka_ota_put_request_t what = request("bin", DATA_BYTES);
    sender.stop_at = AKA_OTA_PUT_PIECE + 7;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_TIMEOUT, put(&what));
    TEST_ASSERT_EQUAL_INT(1, sender.drains);
    TEST_ASSERT_FALSE(exists(DIR "/aka_walkman.bin"));

    what = request("bin", DATA_BYTES);
    what.crc ^= 1;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_CHECKSUM, put(&what));
    TEST_ASSERT_FALSE(exists(DIR "/aka_walkman.bin"));
}

static void only_the_update_files_in_their_sizes(void)
{
    const char *const names[] = {"bin.done", "sig.done", "../x", "other", ""};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const aka_ota_put_request_t what = request(names[i], 10);
        TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_BAD_NAME, put(&what));
    }
    aka_ota_put_request_t what = request("sig", 10);
    what.bytes = AKA_OTA_PUT_MAX_SIG + 1;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_BAD_SIZE, put(&what));
    what = request("bin", 10);
    what.bytes = AKA_OTA_PUT_MAX_IMAGE + 1;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_BAD_SIZE, put(&what));
    what.bytes = 0;
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_BAD_SIZE, put(&what));
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_BAD_NAME, aka_ota_put_remove(DIR, "other", 0, buffer));
}

static void remove_needs_the_right_crc(void)
{
    write_file(DIR "/aka_walkman.bin.done", "abc");
    const uint32_t crc = aka_ota_put_crc(0, "abc", 3);
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_NOT_OURS,
                          aka_ota_put_remove(DIR, "bin.done", crc ^ 1, buffer));
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_OK, aka_ota_put_remove(DIR, "bin.done", crc, buffer));
    TEST_ASSERT_EQUAL_INT(AKA_OTA_PUT_ABSENT,
                          aka_ota_put_remove(DIR, "bin.done", crc, buffer));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(crc_is_zlibs);
    RUN_TEST(a_file_arrives_whole);
    RUN_TEST(a_file_it_did_not_create_stays);
    RUN_TEST(broken_transfers_leave_nothing);
    RUN_TEST(only_the_update_files_in_their_sizes);
    RUN_TEST(remove_needs_the_right_crc);
    return UNITY_END();
}
