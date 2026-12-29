// Parsing of the .sig file, version order and the install steps.
#include <stdlib.h>
#include <string.h>

#include "aka_ota_image.h"

#define MAGIC "AKSG"
#define MAGIC_BYTES 4
#define FORMAT 1
#define FORMAT_AT 4
#define HEADER_LEN_AT 6
#define BOARD_AT 8
#define VERSION_AT (BOARD_AT + AKA_OTA_BOARD_BYTES)
#define SIZE_AT (VERSION_AT + AKA_OTA_VERSION_BYTES)
#define SECTOR_BYTES 4096
#define VERSION_PARTS 3
#define VERSION_PART_MAX 1000000

_Static_assert(SIZE_AT + 4 == AKA_OTA_HEADER_BYTES, "header layout");

const char *aka_ota_result_text(aka_ota_result_t result)
{
    switch (result) {
    case AKA_OTA_OK: return "update ok";
    case AKA_OTA_NO_FILE: return "no update file";
    case AKA_OTA_SIG_MISSING: return "signature missing";
    case AKA_OTA_SIG_INVALID: return "signature invalid";
    case AKA_OTA_BOARD_MISMATCH: return "board mismatch";
    case AKA_OTA_NOT_NEWER: return "version not newer";
    case AKA_OTA_SIZE_MISMATCH: return "size mismatch";
    case AKA_OTA_TOO_LARGE: return "image too large";
    case AKA_OTA_READ_ERROR: return "read error";
    case AKA_OTA_FLASH_ERROR: return "flash error";
    case AKA_OTA_UNCONFIRMED: return "running image not confirmed yet";
    case AKA_OTA_BUSY: return "update already running";
    case AKA_OTA_NO_MEMORY: return "out of memory";
    }
    return "unknown error";
}

static uint16_t get_u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

static uint32_t get_u32(const uint8_t *bytes)
{
    return (uint32_t)get_u16(bytes) | (uint32_t)get_u16(bytes + 2) << 16;
}

aka_ota_result_t aka_ota_sig_parse(const uint8_t *bytes, size_t len, aka_ota_sig_t *out)
{
    if (bytes == NULL || len != AKA_OTA_SIG_BYTES) {
        return AKA_OTA_SIG_MISSING;
    }
    if (memcmp(bytes, MAGIC, MAGIC_BYTES) != 0 || get_u16(bytes + FORMAT_AT) != FORMAT
        || get_u16(bytes + HEADER_LEN_AT) != AKA_OTA_HEADER_BYTES) {
        return AKA_OTA_SIG_INVALID;
    }
    aka_ota_sig_t sig = {.image_bytes = get_u32(bytes + SIZE_AT)};
    memcpy(sig.board, bytes + BOARD_AT, AKA_OTA_BOARD_BYTES);
    memcpy(sig.version, bytes + VERSION_AT, AKA_OTA_VERSION_BYTES);
    memcpy(sig.header, bytes, AKA_OTA_HEADER_BYTES);
    memcpy(sig.signature, bytes + AKA_OTA_HEADER_BYTES, AKA_OTA_RAW_SIG_BYTES);
    *out = sig;
    return AKA_OTA_OK;
}

typedef struct {
    long part[VERSION_PARTS];
    bool valid;
} version_t;

// x.y or x.y.z with an optional "v" in front; "-..." or "+..." is ignored. A
// git description such as "343c78f-dirty" is not a version.
static version_t parse_version(const char *text)
{
    version_t version = {0};
    if (*text == 'v') {
        text++;
    }
    int count = 0;
    while (count < VERSION_PARTS && *text >= '0' && *text <= '9') {
        char *end = NULL;
        const long number = strtol(text, &end, 10);
        if (number > VERSION_PART_MAX) {
            return (version_t){0};
        }
        version.part[count++] = number;
        text = end;
        if (*text != '.' || count == VERSION_PARTS) {
            break;
        }
        text++;
    }
    version.valid = count >= 2 && (*text == '\0' || *text == '-' || *text == '+');
    return version;
}

bool aka_ota_version_is_release(const char *text)
{
    // Exactly x.y or x.y.z: git adds "-3-g1234" or "-dirty" to anything else.
    return parse_version(text).valid && strpbrk(text, "-+") == NULL;
}

bool aka_ota_version_newer(const char *candidate, const char *running)
{
    const version_t next = parse_version(candidate);
    if (!next.valid) {
        return false;
    }
    const version_t now = parse_version(running);
    if (!now.valid) {
        return true;
    }
    for (int i = 0; i < VERSION_PARTS; i++) {
        if (next.part[i] != now.part[i]) {
            return next.part[i] > now.part[i];
        }
    }
    return false;
}

static void report(const aka_ota_install_t *job, int percent)
{
    if (job->progress != NULL) {
        job->progress(job->progress_ctx, percent);
    }
}

typedef enum {
    FROM_CARD,
    FROM_SLOT,
} pass_origin_t;

// SHA-256 of the header and `bytes` bytes from the card or the slot. With
// `copy` the bytes are written to the slot on the way. Progress runs from
// `from` to `to` percent.
static aka_ota_result_t hash_pass(const aka_ota_install_t *job, const aka_ota_sig_t *sig,
                                  pass_origin_t origin, bool copy, int from, int to,
                                  uint8_t digest[AKA_OTA_DIGEST_BYTES])
{
    const aka_ota_source_t *source = job->source;
    const aka_ota_target_t *target = job->target;
    const size_t piece = job->buffer_bytes - job->buffer_bytes % SECTOR_BYTES;
    if (target->hash_start(target->ctx) != ESP_OK
        || target->hash_update(target->ctx, sig->header, sizeof(sig->header)) != ESP_OK) {
        return AKA_OTA_FLASH_ERROR;
    }
    for (uint32_t done = 0; done < sig->image_bytes;) {
        const size_t left = sig->image_bytes - done;
        const size_t len = left < piece ? left : piece;
        if (origin == FROM_CARD) {
            if (source->read(source->ctx, done, job->buffer, len) != ESP_OK) {
                return AKA_OTA_READ_ERROR;
            }
        } else if (target->read(target->ctx, done, job->buffer, len) != ESP_OK) {
            return AKA_OTA_FLASH_ERROR;
        }
        if (copy && target->write(target->ctx, done, job->buffer, len) != ESP_OK) {
            return AKA_OTA_FLASH_ERROR;
        }
        if (target->hash_update(target->ctx, job->buffer, len) != ESP_OK) {
            return AKA_OTA_FLASH_ERROR;
        }
        done += (uint32_t)len;
        report(job, from + (int)((uint64_t)done * (uint64_t)(to - from) / sig->image_bytes));
    }
    return target->hash_finish(target->ctx, digest) == ESP_OK ? AKA_OTA_OK : AKA_OTA_FLASH_ERROR;
}

static aka_ota_result_t erase_slot(const aka_ota_install_t *job, uint32_t bytes, int from, int to)
{
    const aka_ota_target_t *target = job->target;
    const uint32_t end = (bytes + SECTOR_BYTES - 1) / SECTOR_BYTES * SECTOR_BYTES;
    for (uint32_t done = 0; done < end;) {
        const uint32_t left = end - done;
        const uint32_t len = left < AKA_OTA_ERASE_STEP ? left : AKA_OTA_ERASE_STEP;
        if (target->erase(target->ctx, done, len) != ESP_OK) {
            return AKA_OTA_FLASH_ERROR;
        }
        done += len;
        report(job, from + (int)((uint64_t)done * (uint64_t)(to - from) / end));
    }
    return AKA_OTA_OK;
}

// Everything that can be refused before the slot is touched.
static aka_ota_result_t check(const aka_ota_install_t *job, const aka_ota_sig_t *sig,
                              uint8_t digest[AKA_OTA_DIGEST_BYTES])
{
    if (sig->image_bytes == 0 || sig->image_bytes != job->source->bytes) {
        return AKA_OTA_SIZE_MISMATCH;
    }
    if (sig->image_bytes > job->target->slot_bytes) {
        return AKA_OTA_TOO_LARGE;
    }
    const aka_ota_result_t hashed = hash_pass(job, sig, FROM_CARD, false, 0,
                                              AKA_OTA_PERCENT_CHECKED, digest);
    if (hashed != AKA_OTA_OK) {
        return hashed;
    }
    // Board and version are only trusted once the signature is good.
    if (job->target->verify(job->target->ctx, digest, sig->signature) != ESP_OK) {
        return AKA_OTA_SIG_INVALID;
    }
    if (strcmp(sig->board, AKA_OTA_BOARD_ID) != 0) {
        return AKA_OTA_BOARD_MISMATCH;
    }
    if (!job->force && job->running_version != NULL
        && !aka_ota_version_newer(sig->version, job->running_version)) {
        return AKA_OTA_NOT_NEWER;
    }
    return AKA_OTA_OK;
}

aka_ota_result_t aka_ota_install(const aka_ota_install_t *job, const uint8_t *sig_bytes,
                                 size_t sig_len, aka_ota_sig_t *info)
{
    aka_ota_sig_t sig;
    aka_ota_result_t result = aka_ota_sig_parse(sig_bytes, sig_len, &sig);
    if (result != AKA_OTA_OK) {
        return result;
    }
    if (info != NULL) {
        *info = sig;
    }
    if (job->buffer == NULL || job->buffer_bytes < SECTOR_BYTES) {
        return AKA_OTA_FLASH_ERROR;
    }
    uint8_t checked[AKA_OTA_DIGEST_BYTES];
    uint8_t written[AKA_OTA_DIGEST_BYTES];
    report(job, 0);
    result = check(job, &sig, checked);
    if (result == AKA_OTA_OK) {
        result = erase_slot(job, sig.image_bytes, AKA_OTA_PERCENT_CHECKED, 45);
    }
    if (result == AKA_OTA_OK) {
        result = hash_pass(job, &sig, FROM_CARD, true, 45, 85, written);
    }
    if (result == AKA_OTA_OK) {
        // What is in flash, not what the card gave the second time.
        result = hash_pass(job, &sig, FROM_SLOT, false, 85, 98, written);
    }
    if (result != AKA_OTA_OK) {
        return result;
    }
    if (memcmp(checked, written, sizeof(checked)) != 0
        || job->target->check_image(job->target->ctx) != ESP_OK) {
        return AKA_OTA_FLASH_ERROR;
    }
    if (job->target->activate(job->target->ctx) != ESP_OK) {
        return AKA_OTA_FLASH_ERROR;
    }
    report(job, 100);
    return AKA_OTA_OK;
}
