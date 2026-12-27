// TEST BUILDS ONLY (CONFIG_AKA_OTA_SERIAL_PUT): getting the update files onto
// the card over the serial console, on a board whose card cannot be taken to a
// computer. Plain C, tested on the host; the UART is behind aka_ota_put_link_t.
//
// Only <dir>/aka_walkman.bin and .sig can be written. Those two and their .done
// names can be removed. A file that exists is overwritten or removed only when
// the caller names its CRC-32, which tools/put_update.py knows for the files it
// put there and for no others.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_OTA_PUT_MAX_IMAGE (4u * 1024 * 1024)
#define AKA_OTA_PUT_MAX_SIG 256u
// The sender waits for an answer after each piece this long.
#define AKA_OTA_PUT_PIECE 4096u

typedef enum {
    AKA_OTA_PUT_OK,
    AKA_OTA_PUT_BAD_NAME,
    AKA_OTA_PUT_BAD_SIZE,
    AKA_OTA_PUT_NOT_OURS, // exists and its CRC was not named
    AKA_OTA_PUT_ABSENT,
    AKA_OTA_PUT_CARD,
    AKA_OTA_PUT_TIMEOUT,
    AKA_OTA_PUT_CHECKSUM,
} aka_ota_put_result_t;

const char *aka_ota_put_result_text(aka_ota_put_result_t result);

// CRC-32 as zlib.crc32(); start with 0.
uint32_t aka_ota_put_crc(uint32_t crc, const void *data, size_t len);

typedef struct {
    void *ctx;
    // Reads up to `len` bytes; 0 if none came in time, below 0 on an error.
    int (*read)(void *ctx, uint8_t *data, size_t len);
    // Asks for the next piece: `received` bytes are stored.
    void (*ready)(void *ctx, uint32_t received);
    // Throws away what is still coming, so that it is not read as commands.
    void (*drain)(void *ctx);
} aka_ota_put_link_t;

typedef struct {
    const char *name;    // "bin" or "sig"
    uint32_t bytes;
    uint32_t crc;        // of the whole file
    bool has_old_crc;    // the file may exist, with this CRC
    uint32_t old_crc;
    uint8_t *buffer;     // AKA_OTA_PUT_PIECE bytes
} aka_ota_put_request_t;

// Receives a file, reads it back and checks its CRC. A file that was written
// only in part is removed again.
aka_ota_put_result_t aka_ota_put_receive(const char *dir, const aka_ota_put_request_t *request,
                                         const aka_ota_put_link_t *link);

// Size and CRC of "bin", "sig", "bin.done" or "sig.done".
aka_ota_put_result_t aka_ota_put_stat(const char *dir, const char *name, uint8_t *buffer,
                                      uint32_t *bytes, uint32_t *crc);
// Removes one of those four, if its CRC is `crc`.
aka_ota_put_result_t aka_ota_put_remove(const char *dir, const char *name, uint32_t crc,
                                        uint8_t *buffer);

// The console side (aka_ota_put_console.c): `ota put ...`, without those words.
esp_err_t aka_ota_put_command(int argc, char **argv);
