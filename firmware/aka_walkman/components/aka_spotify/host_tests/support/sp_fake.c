#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>

#include "aka_sp_crypto.h"
#include "aka_sp_pb.h"
#include "aka_sp_text.h"
#include "sp_fake.h"

#define INNER_MAX 640

static void encrypt_ecb192(const uint8_t key[24], uint8_t *data, size_t len)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    uint8_t *out = malloc(len + 16);
    int got = 0;
    if (ctx == NULL || out == NULL
        || EVP_EncryptInit_ex(ctx, EVP_aes_192_ecb(), NULL, key, NULL) != 1
        || EVP_CIPHER_CTX_set_padding(ctx, 0) != 1
        || EVP_EncryptUpdate(ctx, out, &got, data, (int)len) != 1 || (size_t)got != len) {
        abort();
    }
    memcpy(data, out, len);
    free(out);
    EVP_CIPHER_CTX_free(ctx);
}

static size_t put_sized(uint8_t *out, const uint8_t *data, size_t len)
{
    size_t at = 0;
    if (len < 0x80) {
        out[at++] = (uint8_t)len;
    } else {
        out[at++] = (uint8_t)((len & 0x7f) | 0x80);
        out[at++] = (uint8_t)(len >> 7);
    }
    memcpy(out + at, data, len);
    return at + len;
}

static void inner_key(const char *user, const char *device_id, uint8_t key[24])
{
    uint8_t secret[20];
    uint8_t stretched[20];
    aka_sp_sha1(device_id, strlen(device_id), secret);
    if (PKCS5_PBKDF2_HMAC((const char *)secret, sizeof(secret), (const unsigned char *)user,
                          (int)strlen(user), 256, EVP_sha1(), sizeof(stretched), stretched)
        != 1) {
        abort();
    }
    aka_sp_sha1(stretched, sizeof(stretched), key);
    memcpy(key + 20, "\0\0\0\x14", 4);
}

void sp_fake_blob(const uint8_t *shared, size_t shared_len, const char *user,
                  const char *device_id, uint32_t type, const uint8_t *auth, size_t auth_len,
                  char *out, size_t size)
{
    uint8_t inner[INNER_MAX] = {0};
    size_t len = 0;
    inner[len++] = 'I';
    len += put_sized(inner + len, (const uint8_t *)user, strlen(user));
    inner[len++] = 'P';
    inner[len++] = (uint8_t)type;
    inner[len++] = 'Q';
    len += put_sized(inner + len, auth, auth_len);
    len = (len + 16) / 16 * 16;
    len = len < 32 ? 32 : len;
    // Opening it XORs every byte with the one 16 before it, from the back.
    for (size_t i = 16; i < len; i++) {
        inner[i] ^= inner[i - 16];
    }
    uint8_t key[24];
    inner_key(user, device_id, key);
    encrypt_ecb192(key, inner, len);

    char text[AKA_SP_BASE64_SIZE(INNER_MAX)];
    const size_t text_len = aka_sp_base64_encode(inner, len, text, sizeof(text));
    uint8_t base[20], checksum_key[20], cipher_key[20];
    aka_sp_sha1(shared, shared_len, base);
    aka_sp_hmac_sha1(base, 16, "checksum", 8, checksum_key);
    aka_sp_hmac_sha1(base, 16, "encryption", 10, cipher_key);
    uint8_t outer[16 + AKA_SP_BASE64_SIZE(INNER_MAX) + 20] = {1, 2, 3, 4, 5};
    uint8_t *body = outer + 16;
    memcpy(body, text, text_len);
    aka_sp_aes128_ctr(cipher_key, outer, body, text_len); // the same both ways
    aka_sp_hmac_sha1(checksum_key, 20, body, text_len, body + text_len);
    if (aka_sp_base64_encode(outer, 16 + text_len + 20, out, size) == 0) {
        abort();
    }
}

static size_t put_part(uint8_t *out, const void *data, size_t len)
{
    out[0] = (uint8_t)(len >> 8);
    out[1] = (uint8_t)len;
    memcpy(out + 2, data, len);
    return 2 + len;
}

static size_t header_part(uint8_t *out, const char *uri, int status)
{
    uint8_t header[256];
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, header, sizeof(header));
    aka_sp_pb_put_string(&w, 1, uri);
    aka_sp_pb_put_uint(&w, 4, (uint64_t)status * 2); // zigzag
    return put_part(out, header, w.len);
}

static size_t frame_start(uint8_t *out, uint64_t sequence, unsigned parts, bool final)
{
    out[0] = 0;
    out[1] = 8;
    for (int i = 0; i < 8; i++) {
        out[2 + i] = (uint8_t)(sequence >> (8 * (7 - i)));
    }
    out[10] = final ? 1 : 2;
    out[11] = 0;
    out[12] = (uint8_t)parts;
    return 13;
}

size_t sp_fake_mercury_packet(uint8_t *out, uint64_t sequence, unsigned parts, const char *uri,
                              int status, const char *body, bool final)
{
    size_t len = frame_start(out, sequence, parts, final);
    if (uri != NULL) {
        len += header_part(out + len, uri, status);
    }
    return len + put_part(out + len, body, strlen(body));
}

size_t sp_fake_mercury(uint8_t *out, size_t size, uint64_t sequence, const char *uri,
                       int status, const void *body, size_t body_len)
{
    if (size < body_len + 300 || body_len > UINT16_MAX) {
        abort();
    }
    size_t len = frame_start(out, sequence, 2, true);
    len += header_part(out + len, uri, status);
    return len + put_part(out + len, body, body_len);
}

static void put_file(aka_sp_pb_writer_t *w, uint8_t first, unsigned format)
{
    uint8_t id[20] = {first, 1, 2, 3};
    const size_t mark = aka_sp_pb_open_message(w, 12);
    aka_sp_pb_put_bytes(w, 1, id, sizeof(id));
    aka_sp_pb_put_uint(w, 2, format);
    aka_sp_pb_close_message(w, mark);
}

size_t sp_fake_track(uint8_t *out, size_t size, const char *title, const char *artist,
                     const char *album, uint32_t duration_ms, const char *forbidden)
{
    const uint8_t gid[16] = {0x11, 0x22};
    const uint8_t cover[20] = {0xc0, 0x5e};
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, out, size);
    aka_sp_pb_put_bytes(&w, 1, gid, sizeof(gid));
    aka_sp_pb_put_string(&w, 2, title);
    const size_t at_album = aka_sp_pb_open_message(&w, 3);
    aka_sp_pb_put_string(&w, 2, album);
    const size_t group = aka_sp_pb_open_message(&w, 17);
    const size_t image = aka_sp_pb_open_message(&w, 1);
    aka_sp_pb_put_bytes(&w, 1, cover, sizeof(cover));
    aka_sp_pb_put_uint(&w, 2, 1); // small
    aka_sp_pb_close_message(&w, image);
    aka_sp_pb_close_message(&w, group);
    aka_sp_pb_close_message(&w, at_album);
    const size_t at_artist = aka_sp_pb_open_message(&w, 4);
    aka_sp_pb_put_string(&w, 2, artist);
    aka_sp_pb_close_message(&w, at_artist);
    aka_sp_pb_put_uint(&w, 7, (uint64_t)duration_ms * 2); // zigzag
    if (forbidden != NULL) {
        const size_t restriction = aka_sp_pb_open_message(&w, 11);
        aka_sp_pb_put_string(&w, 3, forbidden);
        aka_sp_pb_close_message(&w, restriction);
    }
    put_file(&w, SP_FAKE_FILE_96, 0);
    put_file(&w, SP_FAKE_FILE_320, 2);
    put_file(&w, SP_FAKE_FILE_160, 1);
    if (w.overflow) {
        abort();
    }
    return w.len;
}

size_t sp_fake_frame(uint8_t *out, size_t size, const char *ident, uint32_t type,
                     const char *recipient, unsigned tracks, uint32_t index,
                     uint32_t position_ms, uint32_t status)
{
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, out, size);
    aka_sp_pb_put_uint(&w, 1, 1);
    aka_sp_pb_put_string(&w, 2, ident);
    aka_sp_pb_put_uint(&w, 5, type);
    const size_t state = aka_sp_pb_open_message(&w, 12);
    aka_sp_pb_put_string(&w, 2, "spotify:album:made-up");
    aka_sp_pb_put_uint(&w, 4, position_ms);
    aka_sp_pb_put_uint(&w, 5, status);
    aka_sp_pb_put_uint(&w, 26, index);
    for (unsigned i = 0; i < tracks; i++) {
        const uint8_t gid[16] = {(uint8_t)(i + 1)};
        const size_t track = aka_sp_pb_open_message(&w, 27);
        aka_sp_pb_put_bytes(&w, 1, gid, sizeof(gid));
        aka_sp_pb_close_message(&w, track);
    }
    aka_sp_pb_close_message(&w, state);
    if (recipient != NULL) {
        aka_sp_pb_put_string(&w, 18, recipient);
    }
    if (w.overflow) {
        abort();
    }
    return w.len;
}
