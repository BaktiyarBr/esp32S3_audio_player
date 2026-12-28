#include <stdlib.h>
#include <string.h>

#include "aka_sp_ap.h"
#include "aka_sp_crypto.h"
#include "aka_sp_dh.h"
#include "aka_sp_mem.h"
#include "aka_sp_pb.h"

#define HEADER_BYTES 3
#define PATIENCE_MS 5000 // for the rest of what has begun to arrive
#define SLICE_MS 500
#define HELLO_MAX 256
#define RESPONSE_MAX 4096
#define SOFTWARE_VERSION 0x10800000000ull
#define NONCE_BYTES 16
#define PADDING_BYTE 0x1e
#define KEY_BYTES 32
#define DIGESTS 5
#define SYSTEM_NAME "aka-walkman"

// All of `len`, within the patience for each piece.
static bool read_all(const aka_sp_io_t *io, uint8_t *data, size_t len)
{
    uint32_t idle = 0;
    while (len > 0) {
        const int got = io->read(io->ctx, data, len, SLICE_MS);
        if (got < 0) {
            return false;
        }
        if (got == 0) {
            idle += SLICE_MS;
            if (idle >= PATIENCE_MS) {
                return false;
            }
            continue;
        }
        idle = 0;
        data += got;
        len -= (size_t)got;
    }
    return true;
}

static void put_be32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

static uint32_t get_be32(const uint8_t *in)
{
    return (uint32_t)in[0] << 24 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 8 | in[3];
}

// [0 4][length of everything][ClientHello]
static size_t hello(const uint8_t public_key[AKA_SP_DH_BYTES], uint8_t *out, size_t size)
{
    uint8_t nonce[NONCE_BYTES];
    aka_sp_random(nonce, sizeof(nonce));
    const uint8_t padding = PADDING_BYTE;
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, out + 6, size - 6);
    size_t mark = aka_sp_pb_open_message(&w, 10); // build_info
    aka_sp_pb_put_uint(&w, 10, 0);                // product: client
    aka_sp_pb_put_uint(&w, 30, 2);                // platform: Linux x86
    aka_sp_pb_put_uint(&w, 40, SOFTWARE_VERSION);
    aka_sp_pb_close_message(&w, mark);
    aka_sp_pb_put_uint(&w, 30, 0); // cipher suite: Shannon
    mark = aka_sp_pb_open_message(&w, 50);
    const size_t dh = aka_sp_pb_open_message(&w, 10);
    aka_sp_pb_put_bytes(&w, 10, public_key, AKA_SP_DH_BYTES);
    aka_sp_pb_put_uint(&w, 20, 1); // server keys known
    aka_sp_pb_close_message(&w, dh);
    aka_sp_pb_close_message(&w, mark);
    aka_sp_pb_put_bytes(&w, 60, nonce, sizeof(nonce));
    aka_sp_pb_put_bytes(&w, 70, &padding, 1);
    mark = aka_sp_pb_open_message(&w, 80); // feature set
    aka_sp_pb_put_uint(&w, 1, 1);
    aka_sp_pb_close_message(&w, mark);
    if (w.overflow) {
        return 0;
    }
    out[0] = 0;
    out[1] = 4;
    put_be32(out + 2, (uint32_t)(w.len + 6));
    return w.len + 6;
}

static int refusal_code(const uint8_t *message, size_t len)
{
    aka_sp_pb_field_t failed;
    if (!aka_sp_pb_find(message, len, 30, &failed)) {
        return -1;
    }
    return aka_sp_ap_login_error(failed.data, failed.len);
}

// The server's public key in an APResponseMessage.
static bool challenge_key(const uint8_t *message, size_t len, aka_sp_pb_field_t *key)
{
    aka_sp_pb_field_t field;
    return aka_sp_pb_find(message, len, 10, &field)
           && aka_sp_pb_find(field.data, field.len, 10, &field)
           && aka_sp_pb_find(field.data, field.len, 10, &field)
           && aka_sp_pb_find(field.data, field.len, 10, key);
}

// From the shared secret and both packets: the reply's MAC and the two keys.
static bool derive(const uint8_t *shared, size_t shared_len, uint8_t *packets, size_t len,
                   uint8_t proof[AKA_SP_SHA1_BYTES], uint8_t send_key[KEY_BYTES],
                   uint8_t receive_key[KEY_BYTES])
{
    uint8_t digests[DIGESTS * AKA_SP_SHA1_BYTES];
    for (int i = 0; i < DIGESTS; i++) {
        packets[len] = (uint8_t)(i + 1);
        if (!aka_sp_hmac_sha1(shared, shared_len, packets, len + 1,
                              digests + i * AKA_SP_SHA1_BYTES)) {
            return false;
        }
    }
    memcpy(send_key, digests + AKA_SP_SHA1_BYTES, KEY_BYTES);
    memcpy(receive_key, digests + AKA_SP_SHA1_BYTES + KEY_BYTES, KEY_BYTES);
    const bool ok = aka_sp_hmac_sha1(digests, AKA_SP_SHA1_BYTES, packets, len, proof);
    memset(digests, 0, sizeof(digests));
    return ok;
}

// ClientResponsePlaintext, behind its length.
static bool prove(const aka_sp_io_t *io, const uint8_t proof[AKA_SP_SHA1_BYTES])
{
    uint8_t out[64];
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, out + 4, sizeof(out) - 4);
    const size_t response = aka_sp_pb_open_message(&w, 10);
    const size_t dh = aka_sp_pb_open_message(&w, 10);
    aka_sp_pb_put_bytes(&w, 10, proof, AKA_SP_SHA1_BYTES);
    aka_sp_pb_close_message(&w, dh);
    aka_sp_pb_close_message(&w, response);
    aka_sp_pb_close_message(&w, aka_sp_pb_open_message(&w, 20)); // no proof of work
    aka_sp_pb_close_message(&w, aka_sp_pb_open_message(&w, 30)); // no extra crypto
    if (w.overflow) {
        return false;
    }
    put_be32(out, (uint32_t)(w.len + 4));
    return io->write(io->ctx, out, w.len + 4);
}

typedef struct {
    uint8_t secret[AKA_SP_DH_BYTES];
    uint8_t public_key[AKA_SP_DH_BYTES];
    uint8_t shared[AKA_SP_DH_BYTES];
    uint8_t send_key[KEY_BYTES];
    uint8_t receive_key[KEY_BYTES];
    // Both packets as they were on the wire, and one byte for the counter.
    uint8_t packets[HELLO_MAX + RESPONSE_MAX + 1];
} exchange_t;

static bool exchange(aka_sp_ap_t *ap, exchange_t *x, int *error_code)
{
    aka_sp_random(x->secret, sizeof(x->secret));
    aka_sp_dh_public(x->secret, x->public_key);
    const size_t sent = hello(x->public_key, x->packets, HELLO_MAX);
    if (sent == 0 || !ap->io.write(ap->io.ctx, x->packets, sent)) {
        return false;
    }
    uint8_t *reply = x->packets + sent;
    if (!read_all(&ap->io, reply, 4)) {
        return false;
    }
    const uint32_t size = get_be32(reply);
    if (size <= 4 || size > RESPONSE_MAX || !read_all(&ap->io, reply + 4, size - 4)) {
        return false;
    }
    aka_sp_pb_field_t key;
    if (!challenge_key(reply + 4, size - 4, &key)) {
        *error_code = refusal_code(reply + 4, size - 4);
        return false;
    }
    size_t shared_len = 0;
    uint8_t proof[AKA_SP_SHA1_BYTES];
    return aka_sp_dh_shared(x->secret, key.data, key.len, x->shared, &shared_len)
           && derive(x->shared, shared_len, x->packets, sent + size, proof, x->send_key,
                     x->receive_key)
           && prove(&ap->io, proof);
}

bool aka_sp_ap_handshake(aka_sp_ap_t *ap, const aka_sp_io_t *io, uint8_t *buffer,
                         int *error_code)
{
    *error_code = -1;
    *ap = (aka_sp_ap_t){.io = *io, .buffer = buffer};
    exchange_t *x = aka_sp_malloc(sizeof(*x)); // too big for a stack
    if (x == NULL) {
        return false;
    }
    const bool ok = exchange(ap, x, error_code);
    if (ok) {
        aka_sp_shannon_key(&ap->send, x->send_key, KEY_BYTES);
        aka_sp_shannon_key(&ap->receive, x->receive_key, KEY_BYTES);
        ap->secure = true;
    }
    memset(x, 0, sizeof(*x));
    free(x);
    return ok;
}

bool aka_sp_ap_send(aka_sp_ap_t *ap, uint8_t command, const void *data, size_t len)
{
    if (!ap->secure || len > AKA_SP_AP_PAYLOAD_MAX) {
        return false;
    }
    // `data` may be in the work buffer (a ping is sent back): moved first.
    if (len > 0) {
        memmove(ap->buffer + HEADER_BYTES, data, len);
    }
    ap->buffer[0] = command;
    ap->buffer[1] = (uint8_t)(len >> 8);
    ap->buffer[2] = (uint8_t)len;
    uint8_t mac[AKA_SP_SHANNON_MAC_BYTES];
    aka_sp_shannon_nonce(&ap->send, ap->sent++);
    aka_sp_shannon_encrypt(&ap->send, ap->buffer, len + HEADER_BYTES);
    aka_sp_shannon_finish(&ap->send, mac);
    return ap->io.write(ap->io.ctx, ap->buffer, len + HEADER_BYTES)
           && ap->io.write(ap->io.ctx, mac, sizeof(mac));
}

int aka_sp_ap_receive(aka_sp_ap_t *ap, uint32_t wait_ms, uint8_t *command,
                      const uint8_t **data, size_t *len)
{
    if (!ap->secure) {
        return -1;
    }
    uint8_t header[HEADER_BYTES];
    const int first = ap->io.read(ap->io.ctx, header, sizeof(header), wait_ms);
    if (first <= 0) {
        return first < 0 ? -1 : 0;
    }
    if (!read_all(&ap->io, header + first, sizeof(header) - (size_t)first)) {
        return -1;
    }
    aka_sp_shannon_nonce(&ap->receive, ap->received++);
    aka_sp_shannon_decrypt(&ap->receive, header, sizeof(header));
    const size_t size = (size_t)header[1] << 8 | header[2];
    uint8_t theirs[AKA_SP_SHANNON_MAC_BYTES];
    uint8_t ours[AKA_SP_SHANNON_MAC_BYTES];
    if (!read_all(&ap->io, ap->buffer, size)) {
        return -1;
    }
    aka_sp_shannon_decrypt(&ap->receive, ap->buffer, size);
    aka_sp_shannon_finish(&ap->receive, ours);
    if (!read_all(&ap->io, theirs, sizeof(theirs)) || memcmp(ours, theirs, sizeof(ours)) != 0) {
        return -1;
    }
    *command = header[0];
    *data = ap->buffer;
    *len = size;
    return 1;
}

bool aka_sp_ap_login(aka_sp_ap_t *ap, const aka_sp_creds_t *creds, const char *device_id)
{
    uint8_t message[AKA_SP_AUTH_MAX + 256];
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, message, sizeof(message));
    size_t mark = aka_sp_pb_open_message(&w, 10); // credentials
    aka_sp_pb_put_string(&w, 10, creds->user);
    aka_sp_pb_put_uint(&w, 20, creds->auth_type);
    aka_sp_pb_put_bytes(&w, 30, creds->auth, creds->auth_len);
    aka_sp_pb_close_message(&w, mark);
    mark = aka_sp_pb_open_message(&w, 50); // system
    aka_sp_pb_put_uint(&w, 10, 0);         // processor: unknown
    aka_sp_pb_put_uint(&w, 60, 0);         // system: unknown
    aka_sp_pb_put_string(&w, 90, SYSTEM_NAME);
    aka_sp_pb_put_string(&w, 100, device_id);
    aka_sp_pb_close_message(&w, mark);
    aka_sp_pb_put_string(&w, 70, SYSTEM_NAME);
    const bool ok = !w.overflow && aka_sp_ap_send(ap, AKA_SP_CMD_LOGIN, message, w.len);
    memset(message, 0, sizeof(message));
    return ok;
}

bool aka_sp_ap_welcome(const uint8_t *data, size_t len, aka_sp_creds_t *out)
{
    memset(out, 0, sizeof(*out));
    aka_sp_pb_field_t user;
    aka_sp_pb_field_t auth;
    if (!aka_sp_pb_find(data, len, 10, &user) || !aka_sp_pb_find(data, len, 40, &auth)
        || user.len == 0 || user.len >= sizeof(out->user) || auth.len == 0
        || auth.len > sizeof(out->auth)) {
        return false;
    }
    memcpy(out->user, user.data, user.len);
    memcpy(out->auth, auth.data, auth.len);
    out->auth_len = auth.len;
    out->auth_type = (uint32_t)aka_sp_pb_find_uint(data, len, 30, 1);
    return true;
}

int aka_sp_ap_login_error(const uint8_t *data, size_t len)
{
    const uint64_t code = aka_sp_pb_find_uint(data, len, 10, UINT64_MAX);
    return code <= INT32_MAX ? (int)code : -1;
}
