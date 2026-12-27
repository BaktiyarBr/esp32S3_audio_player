// aka_sp_crypto.h on OpenSSL, for the host.
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <stdlib.h>
#include <string.h>

#include "aka_sp_crypto.h"

void aka_sp_random(void *out, size_t len)
{
    if (RAND_bytes(out, (int)len) != 1) {
        abort();
    }
}

bool aka_sp_sha1(const void *data, size_t len, uint8_t out[AKA_SP_SHA1_BYTES])
{
    return SHA1(data, len, out) != NULL;
}

bool aka_sp_hmac_sha1(const void *key, size_t key_len, const void *data, size_t len,
                      uint8_t out[AKA_SP_SHA1_BYTES])
{
    unsigned got = 0;
    return HMAC(EVP_sha1(), key, (int)key_len, data, len, out, &got) != NULL
           && got == AKA_SP_SHA1_BYTES;
}

static bool cipher(const EVP_CIPHER *kind, const uint8_t *key, const uint8_t *iv, uint8_t *data,
                   size_t len)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    uint8_t *out = malloc(len + 16);
    int got = 0;
    const bool ok = ctx != NULL && out != NULL
                    && EVP_DecryptInit_ex(ctx, kind, NULL, key, iv) == 1
                    && EVP_CIPHER_CTX_set_padding(ctx, 0) == 1
                    && EVP_DecryptUpdate(ctx, out, &got, data, (int)len) == 1
                    && (size_t)got == len;
    if (ok) {
        memcpy(data, out, len);
    }
    free(out);
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

bool aka_sp_aes192_ecb_decrypt(const uint8_t key[24], uint8_t *data, size_t len)
{
    return len % 16 == 0 && cipher(EVP_aes_192_ecb(), key, NULL, data, len);
}

bool aka_sp_aes128_ctr(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len)
{
    return cipher(EVP_aes_128_ctr(), key, iv, data, len);
}
