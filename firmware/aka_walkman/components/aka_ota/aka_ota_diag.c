// Test builds only (CONFIG_AKA_OTA_SERIAL_PUT): a signed image was refused on
// the board although it verifies on a computer. When the check says no, this
// logs one line that says which part to look at. It decides nothing.
//
//   ota: diag crc=<c> bytes=<n> sig=<c> key=<c> again=<s> known=<s> heap=<ok|bad>
//
// crc, bytes: of what was hashed, the 60 byte header and the image. On a
//     computer: zlib.crc32(sig[:60] + image). Equal, but the logged digest
//     differs from SHA-256 of the same: the hash is wrong. Different: the
//     bytes read were wrong.
// sig, key: CRC-32 of the 64 signature bytes (sig[60:]) and of the public
//     key point as they are in memory. A wrong one was corrupted on the way.
// again: the same check once more (0 is good, -149 is a bad signature).
// known: a published test signature, which must give 0. Anything else: the
//     check itself does not work at this moment.
// heap: whether the heap's own bookkeeping is intact. Heap poisoning is off,
//     so a stray write into a buffer does not show here.
#include <inttypes.h>
#include <stdbool.h>

#include "aka_ota_verify.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"

static const char *TAG = "ota";

// RFC 6979 A.2.5: P-256 with SHA-256, message "sample".
static const uint8_t KNOWN_POINT[65] = {
    0x04,
    0x60, 0xfe, 0xd4, 0xba, 0x25, 0x5a, 0x9d, 0x31, 0xc9, 0x61, 0xeb, 0x74, 0xc6, 0x35, 0x6d, 0x68,
    0xc0, 0x49, 0xb8, 0x92, 0x3b, 0x61, 0xfa, 0x6c, 0xe6, 0x69, 0x62, 0x2e, 0x60, 0xf2, 0x9f, 0xb6,
    0x79, 0x03, 0xfe, 0x10, 0x08, 0xb8, 0xbc, 0x99, 0xa4, 0x1a, 0xe9, 0xe9, 0x56, 0x28, 0xbc, 0x64,
    0xf2, 0xf1, 0xb2, 0x0c, 0x2d, 0x7e, 0x9f, 0x51, 0x77, 0xa3, 0xc2, 0x94, 0xd4, 0x46, 0x22, 0x99,
};
static const uint8_t KNOWN_DIGEST[AKA_OTA_DIGEST_BYTES] = {
    0xaf, 0x2b, 0xdb, 0xe1, 0xaa, 0x9b, 0x6e, 0xc1, 0xe2, 0xad, 0xe1, 0xd6, 0x94, 0xf4, 0x1f, 0xc7,
    0x1a, 0x83, 0x1d, 0x02, 0x68, 0xe9, 0x89, 0x15, 0x62, 0x11, 0x3d, 0x8a, 0x62, 0xad, 0xd1, 0xbf,
};
static const uint8_t KNOWN_SIGNATURE[AKA_OTA_RAW_SIG_BYTES] = {
    0xef, 0xd4, 0x8b, 0x2a, 0xac, 0xb6, 0xa8, 0xfd, 0x11, 0x40, 0xdd, 0x9c, 0xd4, 0x5e, 0x81, 0xd6,
    0x9d, 0x2c, 0x87, 0x7b, 0x56, 0xaa, 0xf9, 0x91, 0xc3, 0x4d, 0x0e, 0xa8, 0x4e, 0xaf, 0x37, 0x16,
    0xf7, 0xcb, 0x1c, 0x94, 0x2d, 0x65, 0x7c, 0x41, 0xd4, 0x36, 0xc7, 0xa1, 0xb6, 0xe2, 0x9f, 0x65,
    0xf3, 0xe9, 0x00, 0xdb, 0xb9, 0xaf, 0xf4, 0x06, 0x4d, 0xc4, 0xab, 0x2f, 0x84, 0x3a, 0xcd, 0xa8,
};

static uint32_t hashed_crc;
static uint32_t hashed_bytes;

void aka_ota_diag_hash_start(void)
{
    hashed_crc = 0;
    hashed_bytes = 0;
}

void aka_ota_diag_hash_update(const void *data, size_t len)
{
    hashed_crc = esp_rom_crc32_le(hashed_crc, data, (uint32_t)len);
    hashed_bytes += (uint32_t)len;
}

void aka_ota_diag_refused(const uint8_t *point, size_t point_len,
                          const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                          const uint8_t signature[AKA_OTA_RAW_SIG_BYTES])
{
    const psa_status_t again = aka_ota_verify_digest(point, point_len, digest, signature);
    const psa_status_t known = aka_ota_verify_digest(KNOWN_POINT, sizeof(KNOWN_POINT),
                                                     KNOWN_DIGEST, KNOWN_SIGNATURE);
    const bool heap_intact = heap_caps_check_integrity_all(true);
    ESP_LOGE(TAG,
             "diag crc=%08" PRIx32 " bytes=%" PRIu32 " sig=%08" PRIx32 " key=%08" PRIx32
             " again=%d known=%d heap=%s",
             hashed_crc, hashed_bytes,
             esp_rom_crc32_le(0, signature, AKA_OTA_RAW_SIG_BYTES),
             esp_rom_crc32_le(0, point, (uint32_t)point_len), (int)again, (int)known,
             heap_intact ? "ok" : "bad");
}
