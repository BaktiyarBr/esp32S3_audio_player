// Two layers, as librespot and cspot open them: the outer one is keyed by the
// secret shared with the app (AES-128-CTR, HMAC-SHA1 checked), the inner one by
// the device id and the user name (PBKDF2, AES-192).
#include <stdlib.h>
#include <string.h>

#include "aka_sp_blob.h"
#include "aka_sp_crypto.h"
#include "aka_sp_mem.h"
#include "aka_sp_text.h"

#define IV_BYTES 16
#define MAC_BYTES AKA_SP_SHA1_BYTES
#define OUTER_MAX (AKA_SP_BLOB_TEXT_MAX * 3 / 4)
#define INNER_MAX (OUTER_MAX * 3 / 4)
#define BLOCK 16
#define ROUNDS 256

typedef struct {
    uint8_t outer[OUTER_MAX];
    uint8_t inner[INNER_MAX];
} work_t;

static bool equal(const uint8_t *a, const uint8_t *b, size_t len)
{
    uint8_t differs = 0;
    for (size_t i = 0; i < len; i++) {
        differs |= a[i] ^ b[i];
    }
    return differs == 0;
}

// Takes off the layer of the shared secret; the plain text is base64 again.
static bool open_outer(const uint8_t *shared, size_t shared_len, const char *blob, work_t *work,
                       const uint8_t **text, size_t *text_len)
{
    size_t len = 0;
    const size_t chars = strnlen(blob, AKA_SP_BLOB_TEXT_MAX);
    if (chars >= AKA_SP_BLOB_TEXT_MAX
        || !aka_sp_base64_decode(blob, chars, work->outer, sizeof(work->outer), &len)
        || len <= IV_BYTES + MAC_BYTES) {
        return false;
    }
    uint8_t base[AKA_SP_SHA1_BYTES];
    uint8_t checksum_key[AKA_SP_SHA1_BYTES];
    uint8_t cipher_key[AKA_SP_SHA1_BYTES];
    uint8_t mac[AKA_SP_SHA1_BYTES];
    uint8_t *body = work->outer + IV_BYTES;
    const size_t body_len = len - IV_BYTES - MAC_BYTES;
    const bool ok = aka_sp_sha1(shared, shared_len, base)
                    && aka_sp_hmac_sha1(base, BLOCK, "checksum", 8, checksum_key)
                    && aka_sp_hmac_sha1(base, BLOCK, "encryption", 10, cipher_key)
                    && aka_sp_hmac_sha1(checksum_key, sizeof(checksum_key), body, body_len, mac)
                    && equal(mac, body + body_len, MAC_BYTES)
                    && aka_sp_aes128_ctr(cipher_key, work->outer, body, body_len);
    *text = body;
    *text_len = body_len;
    return ok;
}

// PBKDF2-HMAC-SHA1 for its first block, which is all that is needed.
static bool derive(const uint8_t *secret, const char *user, uint8_t out[AKA_SP_SHA1_BYTES])
{
    uint8_t salt[AKA_SP_USER_MAX + 4];
    const size_t user_len = strnlen(user, AKA_SP_USER_MAX - 1);
    memcpy(salt, user, user_len);
    memcpy(salt + user_len, "\0\0\0\1", 4);
    uint8_t u[AKA_SP_SHA1_BYTES];
    if (!aka_sp_hmac_sha1(secret, AKA_SP_SHA1_BYTES, salt, user_len + 4, u)) {
        return false;
    }
    memcpy(out, u, sizeof(u));
    for (int round = 1; round < ROUNDS; round++) {
        uint8_t next[AKA_SP_SHA1_BYTES];
        if (!aka_sp_hmac_sha1(secret, AKA_SP_SHA1_BYTES, u, sizeof(u), next)) {
            return false;
        }
        for (size_t i = 0; i < sizeof(u); i++) {
            u[i] = next[i];
            out[i] ^= next[i];
        }
    }
    return true;
}

static bool open_inner(const char *device_id, const char *user, uint8_t *data, size_t len)
{
    if (len < 2 * BLOCK || len % BLOCK != 0) {
        return false;
    }
    uint8_t secret[AKA_SP_SHA1_BYTES];
    uint8_t stretched[AKA_SP_SHA1_BYTES];
    uint8_t key[24] = {0};
    if (!aka_sp_sha1(device_id, strlen(device_id), secret) || !derive(secret, user, stretched)
        || !aka_sp_sha1(stretched, sizeof(stretched), key)) {
        return false;
    }
    key[23] = AKA_SP_SHA1_BYTES; // the length, big endian, behind the hash
    if (!aka_sp_aes192_ecb_decrypt(key, data, len)) {
        return false;
    }
    for (size_t i = len - 1; i >= BLOCK; i--) {
        data[i] ^= data[i - BLOCK];
    }
    return true;
}

typedef struct {
    const uint8_t *at;
    const uint8_t *end;
    bool bad;
} cursor_t;

static uint32_t take_byte(cursor_t *c)
{
    if (c->at >= c->end) {
        c->bad = true;
        return 0;
    }
    return *c->at++;
}

// Seven bits and a flag, then eight more.
static uint32_t take_int(cursor_t *c)
{
    const uint32_t low = take_byte(c);
    if ((low & 0x80) == 0) {
        return low;
    }
    return (low & 0x7f) | (take_byte(c) << 7);
}

static const uint8_t *take_bytes(cursor_t *c, size_t *len)
{
    *len = take_int(c);
    if ((size_t)(c->end - c->at) < *len) {
        c->bad = true;
        *len = 0;
        return c->at;
    }
    const uint8_t *bytes = c->at;
    c->at += *len;
    return bytes;
}

static bool parse(const uint8_t *data, size_t len, aka_sp_creds_t *out)
{
    cursor_t c = {.at = data, .end = data + len};
    size_t skipped = 0;
    size_t auth_len = 0;
    (void)take_byte(&c); // 'I'
    (void)take_bytes(&c, &skipped);
    (void)take_byte(&c); // 'P'
    const uint32_t type = take_int(&c);
    (void)take_byte(&c); // 'Q'
    const uint8_t *auth = take_bytes(&c, &auth_len);
    if (c.bad || auth_len == 0 || auth_len > sizeof(out->auth)) {
        return false;
    }
    out->auth_type = type;
    out->auth_len = auth_len;
    memcpy(out->auth, auth, auth_len);
    return true;
}

bool aka_sp_blob_decode(const uint8_t *shared, size_t shared_len, const char *blob,
                        const char *user, const char *device_id, aka_sp_creds_t *out)
{
    memset(out, 0, sizeof(*out));
    const size_t user_len = strnlen(user, AKA_SP_USER_MAX);
    if (user_len == 0 || user_len >= AKA_SP_USER_MAX) {
        return false;
    }
    // Too big for a task's stack.
    work_t *work = aka_sp_malloc(sizeof(*work));
    if (work == NULL) {
        return false;
    }
    const uint8_t *text = NULL;
    size_t text_len = 0;
    size_t len = 0;
    const bool ok = open_outer(shared, shared_len, blob, work, &text, &text_len)
                    && aka_sp_base64_decode((const char *)text, text_len, work->inner,
                                            sizeof(work->inner), &len)
                    && open_inner(device_id, user, work->inner, len)
                    && parse(work->inner, len, out);
    memset(work, 0, sizeof(*work));
    free(work);
    if (ok) {
        memcpy(out->user, user, user_len);
    } else {
        memset(out, 0, sizeof(*out));
    }
    return ok;
}
