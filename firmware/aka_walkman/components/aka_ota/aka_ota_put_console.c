// TEST BUILDS ONLY: `ota put` on the board. The command takes the bytes from
// the console UART itself; it runs in the console task, which is the only
// reader.
//
//   ota put stat
//   ota put <bin|sig> <bytes> <crc32> [<crc32 of the file it replaces>]
//   ota put rm <bin|sig|bin.done|sig.done> <crc32>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_ota_app.h"
#include "aka_ota_files.h"
#include "aka_ota_put.h"
#include "aka_sd.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#define PIECE_TIMEOUT_MS 10000
#define QUIET_MS 2000
#define USAGE "usage: ota put stat | <bin|sig> <bytes> <crc> [<old crc>] | rm <name> <crc>"

static int link_read(void *ctx, uint8_t *data, size_t len)
{
    (void)ctx;
    size_t waiting = 0;
    // Take what is there; else wait for the first byte.
    if (uart_get_buffered_data_len(CONFIG_ESP_CONSOLE_UART_NUM, &waiting) != ESP_OK) {
        return -1;
    }
    const size_t want = waiting == 0 ? 1 : waiting < len ? waiting : len;
    return uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, data, want,
                           pdMS_TO_TICKS(PIECE_TIMEOUT_MS));
}

static void link_ready(void *ctx, uint32_t received)
{
    (void)ctx;
    printf("ota: put ready %" PRIu32 "\n", received);
    fflush(stdout);
}

static void link_drain(void *ctx)
{
    (void)ctx;
    uint8_t byte = 0;
    while (uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, &byte, 1, pdMS_TO_TICKS(QUIET_MS)) > 0) {
    }
}

static bool parse_number(const char *text, int base, uint32_t *out)
{
    char *end = NULL;
    errno = 0;
    const unsigned long value = strtoul(text, &end, base);
    if (end == text || *end != '\0' || errno != 0 || value > UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

static esp_err_t result_of(aka_ota_put_result_t result)
{
    return result == AKA_OTA_PUT_OK ? ESP_OK
                                    : aka_console_fail("%s", aka_ota_put_result_text(result));
}

static esp_err_t run_stat(uint8_t *buffer)
{
    static const char *const names[] = {"bin", "sig", "bin.done", "sig.done"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        uint32_t bytes = 0;
        uint32_t crc = 0;
        const aka_ota_put_result_t result =
            aka_ota_put_stat(AKA_OTA_UPDATE_DIR, names[i], buffer, &bytes, &crc);
        if (result == AKA_OTA_PUT_OK) {
            printf("ota: file %s bytes=%" PRIu32 " crc=%08" PRIx32 "\n", names[i], bytes, crc);
        } else if (result == AKA_OTA_PUT_ABSENT) {
            printf("ota: file %s absent\n", names[i]);
        } else {
            return result_of(result);
        }
    }
    return ESP_OK;
}

static esp_err_t run_receive(int argc, char **argv, uint8_t *buffer)
{
    aka_ota_put_request_t request = {.name = argv[0], .buffer = buffer,
                                     .has_old_crc = argc == 4};
    if (!parse_number(argv[1], 10, &request.bytes) || !parse_number(argv[2], 16, &request.crc) ||
        (request.has_old_crc && !parse_number(argv[3], 16, &request.old_crc))) {
        return aka_console_fail(USAGE);
    }
    const aka_ota_put_link_t link = {.read = link_read, .ready = link_ready,
                                     .drain = link_drain};
    return result_of(aka_ota_put_receive(AKA_OTA_UPDATE_DIR, &request, &link));
}

static esp_err_t run_remove(char **argv, uint8_t *buffer)
{
    uint32_t crc = 0;
    if (!parse_number(argv[2], 16, &crc)) {
        return aka_console_fail(USAGE);
    }
    return result_of(aka_ota_put_remove(AKA_OTA_UPDATE_DIR, argv[1], crc, buffer));
}

static esp_err_t dispatch(int argc, char **argv, uint8_t *buffer)
{
    if (argc == 1 && strcmp(argv[0], "stat") == 0) {
        return run_stat(buffer);
    }
    if (argc == 3 && strcmp(argv[0], "rm") == 0) {
        return run_remove(argv, buffer);
    }
    if (argc == 3 || argc == 4) {
        return run_receive(argc, argv, buffer);
    }
    return aka_console_fail(USAGE);
}

esp_err_t aka_ota_put_command(int argc, char **argv)
{
    // An install reads the files that this command changes.
    if (aka_ota_app_busy()) {
        return aka_console_fail("an update is at work, try again");
    }
    if (!aka_sd_is_mounted()) {
        return aka_console_fail("no card");
    }
    uint8_t *buffer = heap_caps_malloc_prefer(AKA_OTA_PUT_PIECE, 2,
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                              MALLOC_CAP_DEFAULT);
    if (buffer == NULL) {
        return aka_console_fail("out of memory");
    }
    const esp_err_t err = dispatch(argc, argv, buffer);
    heap_caps_free(buffer);
    return err;
}
