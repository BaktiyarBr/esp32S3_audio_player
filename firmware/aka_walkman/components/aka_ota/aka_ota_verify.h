// The signature check, and what a test build logs when it says no.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_ota_image.h"
#include "psa/crypto.h"
#include "sdkconfig.h"

// ECDSA P-256 over a SHA-256 digest with `point`, an uncompressed public key.
// PSA_SUCCESS only for a good signature.
psa_status_t aka_ota_verify_digest(const uint8_t *point, size_t point_len,
                                   const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                                   const uint8_t signature[AKA_OTA_RAW_SIG_BYTES]);

#if CONFIG_AKA_OTA_SERIAL_PUT
// Test builds only (aka_ota_diag.c): keeps a CRC-32 of what goes into the hash.
void aka_ota_diag_hash_start(void);
void aka_ota_diag_hash_update(const void *data, size_t len);
// Logs what tells a bad file from a fault of the check. Changes no verdict.
void aka_ota_diag_refused(const uint8_t *point, size_t point_len,
                          const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                          const uint8_t signature[AKA_OTA_RAW_SIG_BYTES]);
#endif
