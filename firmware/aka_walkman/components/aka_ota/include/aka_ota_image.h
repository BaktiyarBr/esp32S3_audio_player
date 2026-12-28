// The signed update format and the steps that check and write an image. Plain C:
// flash and crypto come in through aka_ota_target_t, so the host tests run it.
//
// <name>.sig is AKA_OTA_SIG_BYTES long (tools/sign_image.py writes it):
//   "AKSG", u16 format (1), u16 header bytes (60), char board[16],
//   char version[32], u32 image bytes, then the 64 byte signature (r, s).
// The signature is ECDSA P-256 over SHA-256(header || image). Little endian.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_OTA_BOARD_ID "aka_walkman_v1"
#define AKA_OTA_BOARD_BYTES 16
#define AKA_OTA_VERSION_BYTES 32
#define AKA_OTA_HEADER_BYTES 60
#define AKA_OTA_RAW_SIG_BYTES 64
#define AKA_OTA_SIG_BYTES (AKA_OTA_HEADER_BYTES + AKA_OTA_RAW_SIG_BYTES)
#define AKA_OTA_DIGEST_BYTES 32
// Flash is erased in pieces of this size, so that progress can be shown.
#define AKA_OTA_ERASE_STEP (64 * 1024)
// Progress up to here is checking only: nothing has been erased or refused yet.
#define AKA_OTA_PERCENT_CHECKED 15

typedef enum {
    AKA_OTA_OK,
    AKA_OTA_NO_FILE,       // there is no update file
    AKA_OTA_SIG_MISSING,   // no .sig, or not AKA_OTA_SIG_BYTES long
    AKA_OTA_SIG_INVALID,
    AKA_OTA_BOARD_MISMATCH,
    AKA_OTA_NOT_NEWER,
    AKA_OTA_SIZE_MISMATCH, // the image is not as long as the header says
    AKA_OTA_TOO_LARGE,     // for the slot
    AKA_OTA_READ_ERROR,    // the card
    AKA_OTA_FLASH_ERROR,
    AKA_OTA_UNCONFIRMED,   // the running image is still on trial
    AKA_OTA_BUSY,          // another update is running
    AKA_OTA_NO_MEMORY,
} aka_ota_result_t;

// What follows "ota: " in the log, e.g. "signature invalid".
const char *aka_ota_result_text(aka_ota_result_t result);

typedef struct {
    char board[AKA_OTA_BOARD_BYTES + 1];
    char version[AKA_OTA_VERSION_BYTES + 1];
    uint32_t image_bytes;
    uint8_t header[AKA_OTA_HEADER_BYTES]; // as signed
    uint8_t signature[AKA_OTA_RAW_SIG_BYTES];
} aka_ota_sig_t;

// AKA_OTA_SIG_MISSING for a wrong length, AKA_OTA_SIG_INVALID for a header that
// is not ours.
aka_ota_result_t aka_ota_sig_parse(const uint8_t *bytes, size_t len, aka_ota_sig_t *out);

// Whether the version is a plain x.y or x.y.z, set for a release. A build whose
// version comes from git is a development build.
bool aka_ota_version_is_release(const char *text);

// True if `candidate` is an x.y or x.y.z version above `running`. A running
// version of another form (a development build) counts as older than any.
bool aka_ota_version_newer(const char *candidate, const char *running);

// The image as it comes from the card. read() fills exactly `len` bytes from
// `offset` or fails.
typedef struct {
    void *ctx;
    uint32_t bytes;
    esp_err_t (*read)(void *ctx, uint32_t offset, void *data, size_t len);
} aka_ota_source_t;

// The slot the image goes to, and the crypto that checks it.
typedef struct {
    void *ctx;
    esp_err_t (*hash_start)(void *ctx);
    esp_err_t (*hash_update)(void *ctx, const void *data, size_t len);
    esp_err_t (*hash_finish)(void *ctx, uint8_t digest[AKA_OTA_DIGEST_BYTES]);
    // ESP_OK only for a good signature of the digest with the built-in key.
    esp_err_t (*verify)(void *ctx, const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                        const uint8_t signature[AKA_OTA_RAW_SIG_BYTES]);
    uint32_t slot_bytes;
    // offset and len are multiples of the 4 KB sector.
    esp_err_t (*erase)(void *ctx, uint32_t offset, uint32_t len);
    esp_err_t (*write)(void *ctx, uint32_t offset, const void *data, size_t len);
    esp_err_t (*read)(void *ctx, uint32_t offset, void *data, size_t len);
    // The written slot holds a bootable image for this chip.
    esp_err_t (*check_image)(void *ctx);
    // Makes the slot the one to boot, on trial. The only step that changes
    // what boots next.
    esp_err_t (*activate)(void *ctx);
} aka_ota_target_t;

typedef struct {
    const aka_ota_source_t *source;
    const aka_ota_target_t *target;
    const char *running_version; // NULL: any version is accepted
    bool force;                  // accept a version that is not newer
    uint8_t *buffer;             // scratch for reading and writing
    size_t buffer_bytes;         // at least 4096
    // May be NULL. `percent` runs from 0 to 100.
    void (*progress)(void *ctx, int percent);
    void *progress_ctx;
} aka_ota_install_t;

// Checks `sig` against the whole image before anything is erased, writes the
// slot, reads it back and only then activates it. `info` (may be NULL) gets the
// parsed .sig when it could be parsed.
aka_ota_result_t aka_ota_install(const aka_ota_install_t *job, const uint8_t *sig, size_t sig_len,
                                 aka_ota_sig_t *info);
