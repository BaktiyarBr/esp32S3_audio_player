// The crypto the protocol needs, on the chip: PSA Crypto. The host tests have
// their own, on OpenSSL.
#include "aka_sp_crypto.h"
#include "esp_log.h"
#include "esp_random.h"
#include "psa/crypto.h"

#define AES_BLOCK 16
#define ECB_PIECE 64
#define CTR_PIECE 512

void aka_sp_random(void *out, size_t len)
{
    esp_fill_random(out, len); // true random while Wi-Fi is on, as it is here
}

bool aka_sp_sha1(const void *data, size_t len, uint8_t out[AKA_SP_SHA1_BYTES])
{
    size_t got = 0;
    return psa_crypto_init() == PSA_SUCCESS
           && psa_hash_compute(PSA_ALG_SHA_1, data, len, out, AKA_SP_SHA1_BYTES, &got)
                  == PSA_SUCCESS
           && got == AKA_SP_SHA1_BYTES;
}

static bool import_key(psa_key_type_t type, psa_algorithm_t algorithm, psa_key_usage_t usage,
                       const uint8_t *key, size_t len, psa_key_id_t *id)
{
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, type);
    psa_set_key_algorithm(&attributes, algorithm);
    psa_set_key_usage_flags(&attributes, usage);
    return psa_crypto_init() == PSA_SUCCESS
           && psa_import_key(&attributes, key, len, id) == PSA_SUCCESS;
}

bool aka_sp_hmac_sha1(const void *key, size_t key_len, const void *data, size_t len,
                      uint8_t out[AKA_SP_SHA1_BYTES])
{
    psa_key_id_t id = 0;
    if (!import_key(PSA_KEY_TYPE_HMAC, PSA_ALG_HMAC(PSA_ALG_SHA_1), PSA_KEY_USAGE_SIGN_MESSAGE, key,
                    key_len, &id)) {
        return false;
    }
    size_t got = 0;
    const psa_status_t status = psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_1), data, len, out,
                                                AKA_SP_SHA1_BYTES, &got);
    (void)psa_destroy_key(id);
    return status == PSA_SUCCESS && got == AKA_SP_SHA1_BYTES;
}

bool aka_sp_aes192_ecb_decrypt(const uint8_t key[24], uint8_t *data, size_t len)
{
    psa_key_id_t id = 0;
    if (len % AES_BLOCK != 0
        || !import_key(PSA_KEY_TYPE_AES, PSA_ALG_ECB_NO_PADDING, PSA_KEY_USAGE_DECRYPT, key, 24,
                       &id)) {
        return false;
    }
    // In parts, not in one call: the chip has no AES-192, and the one call of the
    // hardware driver logs an error before PSA goes on to do it in software.
    psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
    bool ok = psa_cipher_decrypt_setup(&operation, id, PSA_ALG_ECB_NO_PADDING) == PSA_SUCCESS;
    for (size_t at = 0; ok && at < len; at += ECB_PIECE) {
        const size_t piece = len - at < ECB_PIECE ? len - at : ECB_PIECE;
        uint8_t plain[ECB_PIECE];
        size_t got = 0;
        ok = psa_cipher_update(&operation, data + at, piece, plain, sizeof(plain), &got)
                 == PSA_SUCCESS
             && got == piece;
        for (size_t i = 0; ok && i < got; i++) {
            data[at + i] = plain[i];
        }
    }
    (void)psa_cipher_abort(&operation);
    (void)psa_destroy_key(id);
    if (!ok) {
        ESP_LOGE("spotify", "AES-192 failed");
    }
    return ok;
}

bool aka_sp_aes128_ctr(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len)
{
    psa_key_id_t id = 0;
    if (!import_key(PSA_KEY_TYPE_AES, PSA_ALG_CTR, PSA_KEY_USAGE_DECRYPT, key, 16, &id)) {
        return false;
    }
    psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
    bool ok = psa_cipher_decrypt_setup(&operation, id, PSA_ALG_CTR) == PSA_SUCCESS
              && psa_cipher_set_iv(&operation, iv, AES_BLOCK) == PSA_SUCCESS;
    // In pieces, over itself: the output never gets ahead of the input.
    for (size_t at = 0; ok && at < len; at += CTR_PIECE) {
        const size_t piece = len - at < CTR_PIECE ? len - at : CTR_PIECE;
        uint8_t plain[CTR_PIECE + AES_BLOCK];
        size_t got = 0;
        ok = psa_cipher_update(&operation, data + at, piece, plain, sizeof(plain), &got)
                 == PSA_SUCCESS
             && got == piece;
        for (size_t i = 0; ok && i < got; i++) {
            data[at + i] = plain[i];
        }
    }
    (void)psa_cipher_abort(&operation);
    (void)psa_destroy_key(id);
    return ok;
}
