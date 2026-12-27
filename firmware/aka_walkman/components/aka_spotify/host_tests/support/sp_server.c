#include <stdlib.h>
#include <string.h>

#include "aka_sp_crypto.h"
#include "aka_sp_dh.h"
#include "aka_sp_mercury.h"
#include "aka_sp_pb.h"
#include "aka_sp_shannon.h"
#include "sp_fake.h"
#include "sp_server.h"

#define PIPE_BYTES (256 * 1024)

typedef enum { WANT_HELLO, WANT_PROOF, SECURE } stage_t;

sp_server_t sp_server;

static struct {
    stage_t stage;
    bool open;
    uint8_t in[PIPE_BYTES]; // from the player, not handled yet
    size_t in_len;
    uint8_t out[PIPE_BYTES]; // to the player
    size_t out_len;
    size_t out_at;
    aka_sp_shannon_t send;
    aka_sp_shannon_t receive;
    uint32_t sent;
    uint32_t received;
    bool header_open; // the header of a packet is decrypted
    uint8_t header[3];
    uint8_t proof[20];
    uint64_t sequence; // of events
} link;

void sp_server_reset(void)
{
    memset(&sp_server, 0, sizeof(sp_server));
    sp_server.login_error = -1;
    sp_server.key_error = -1;
    link.open = false;
}

static void queue(const void *data, size_t len)
{
    if (link.out_at == link.out_len) {
        link.out_at = link.out_len = 0;
    }
    if (len > PIPE_BYTES - link.out_len) {
        abort();
    }
    memcpy(link.out + link.out_len, data, len);
    link.out_len += len;
}

static void packet(uint8_t command, const void *data, size_t len)
{
    static uint8_t buffer[70000];
    uint8_t mac[4];
    buffer[0] = command;
    buffer[1] = (uint8_t)(len >> 8);
    buffer[2] = (uint8_t)len;
    memcpy(buffer + 3, data, len);
    aka_sp_shannon_nonce(&link.send, link.sent++);
    aka_sp_shannon_encrypt(&link.send, buffer, len + 3);
    aka_sp_shannon_finish(&link.send, mac);
    queue(buffer, len + 3);
    queue(mac, sizeof(mac));
}

static void mercury_reply(uint8_t command, uint64_t sequence, const char *uri, const void *body,
                          size_t len)
{
    static uint8_t buffer[70000];
    packet(command, buffer,
           sp_fake_mercury(buffer, sizeof(buffer), sequence, uri, 200, body, len));
}

void sp_server_frame(const void *frame, size_t len)
{
    mercury_reply(AKA_SP_CMD_MERCURY_EVENT, ++link.sequence + 100000,
                  "hm://remote/user/" SP_SERVER_USER "/", frame, len);
}

void sp_server_ping(uint32_t seconds)
{
    const uint8_t data[] = {(uint8_t)(seconds >> 24), (uint8_t)(seconds >> 16),
                            (uint8_t)(seconds >> 8), (uint8_t)seconds};
    packet(AKA_SP_CMD_PING, data, sizeof(data));
}

void sp_server_drop(void)
{
    link.open = false;
}

// ---------------- the key exchange ----------------

static void hello(void)
{
    if (link.in_len < 6) {
        return;
    }
    const size_t size = (size_t)link.in[4] << 8 | link.in[5];
    if (link.in_len < size) {
        return;
    }
    aka_sp_pb_field_t field;
    if (link.in[0] != 0 || link.in[1] != 4
        || !aka_sp_pb_find(link.in + 6, size - 6, 50, &field)
        || !aka_sp_pb_find(field.data, field.len, 10, &field)
        || !aka_sp_pb_find(field.data, field.len, 10, &field)) {
        sp_server.broken = true;
        return;
    }
    uint8_t secret[96], public_key[96], shared[96];
    size_t shared_len = 0;
    aka_sp_random(secret, sizeof(secret));
    aka_sp_dh_public(secret, public_key);
    if (!aka_sp_dh_shared(secret, field.data, field.len, shared, &shared_len)) {
        sp_server.broken = true;
        return;
    }
    uint8_t reply[256];
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, reply + 4, sizeof(reply) - 4);
    const size_t a = aka_sp_pb_open_message(&w, 10);
    const size_t b = aka_sp_pb_open_message(&w, 10);
    const size_t c = aka_sp_pb_open_message(&w, 10);
    aka_sp_pb_put_bytes(&w, 10, public_key, sizeof(public_key));
    aka_sp_pb_close_message(&w, c);
    aka_sp_pb_close_message(&w, b);
    aka_sp_pb_close_message(&w, a);
    const size_t total = w.len + 4;
    reply[0] = 0;
    reply[1] = 0;
    reply[2] = (uint8_t)(total >> 8);
    reply[3] = (uint8_t)total;

    static uint8_t both[1024];
    memcpy(both, link.in, size);
    memcpy(both + size, reply, total);
    uint8_t digests[100];
    for (int i = 0; i < 5; i++) {
        both[size + total] = (uint8_t)(i + 1);
        aka_sp_hmac_sha1(shared, shared_len, both, size + total + 1, digests + 20 * i);
    }
    aka_sp_hmac_sha1(digests, 20, both, size + total, link.proof);
    // Its sending key is the player's receiving one.
    aka_sp_shannon_key(&link.receive, digests + 20, 32);
    aka_sp_shannon_key(&link.send, digests + 52, 32);
    queue(reply, total);
    link.in_len = 0;
    link.stage = WANT_PROOF;
}

static void proof(void)
{
    if (link.in_len < 4) {
        return;
    }
    const size_t size = (size_t)link.in[2] << 8 | link.in[3];
    if (link.in_len < size) {
        return;
    }
    aka_sp_pb_field_t field;
    if (!aka_sp_pb_find(link.in + 4, size - 4, 10, &field)
        || !aka_sp_pb_find(field.data, field.len, 10, &field)
        || !aka_sp_pb_find(field.data, field.len, 10, &field) || field.len != 20
        || memcmp(field.data, link.proof, 20) != 0) {
        sp_server.broken = true;
        return;
    }
    memmove(link.in, link.in + size, link.in_len - size);
    link.in_len -= size;
    link.stage = SECURE;
}

// ---------------- the packets ----------------

static void login(void)
{
    sp_server.logins++;
    if (sp_server.login_error >= 0) {
        const uint8_t failed[] = {0x50, (uint8_t)sp_server.login_error}; // field 10
        packet(AKA_SP_CMD_LOGIN_FAILED, failed, sizeof(failed));
        return;
    }
    uint8_t welcome[128];
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, welcome, sizeof(welcome));
    aka_sp_pb_put_string(&w, 10, SP_SERVER_USER);
    aka_sp_pb_put_uint(&w, 30, 1);
    aka_sp_pb_put_bytes(&w, 40, "reusable", 8);
    packet(AKA_SP_CMD_WELCOME, welcome, w.len);
    packet(AKA_SP_CMD_COUNTRY, "DE", 2);
    if (sp_server.product != NULL) {
        char xml[128] = "<products><product><type>";
        strcat(xml, sp_server.product);
        strcat(xml, "</type></product></products>");
        packet(AKA_SP_CMD_PRODUCT_INFO, xml, strlen(xml));
    }
}

static void player_frame(const uint8_t *data, size_t len)
{
    sp_server.frames++;
    aka_sp_frame_t frame;
    aka_sp_pb_field_t device;
    if (!aka_sp_spirc_read(data, len, "the-server", &frame)) {
        sp_server.broken = true;
        return;
    }
    sp_server.type = frame.type;
    sp_server.status = frame.status;
    sp_server.position_ms = frame.position_ms;
    sp_server.active = frame.sender_active;
    if (aka_sp_pb_find(data, len, 7, &device)) {
        sp_server.volume = (uint32_t)aka_sp_pb_find_uint(device.data, device.len, 12, 0);
    }
}

// A request: [2: 8][sequence][flags][parts][header][body].
static void mercury(uint8_t command, const uint8_t *data, size_t len)
{
    uint64_t sequence = 0;
    for (int i = 0; i < 8; i++) {
        sequence = sequence << 8 | data[2 + i];
    }
    const size_t header_len = (size_t)data[13] << 8 | data[14];
    char uri[192] = "";
    char method[8] = "";
    aka_sp_pb_field_t field;
    if (aka_sp_pb_find(data + 15, header_len, 1, &field)) {
        aka_sp_pb_text(&field, uri, sizeof(uri));
    }
    if (aka_sp_pb_find(data + 15, header_len, 3, &field)) {
        aka_sp_pb_text(&field, method, sizeof(method));
    }
    if (command == AKA_SP_CMD_MERCURY_SUBSCRIBE) {
        sp_server.subscriptions++;
        mercury_reply(command, sequence, uri, "", 0);
    } else if (strncmp(uri, "hm://metadata/3/", 16) == 0) {
        sp_server.meta_requests++;
        uint8_t track[1024];
        const size_t n = sp_fake_track(track, sizeof(track), "A title", "An artist", "An album",
                                       200000, sp_server.track_forbidden ? "DE" : NULL);
        mercury_reply(command, sequence, uri, track, n);
    } else if (strcmp(method, "SEND") == 0 && len > 17 + header_len) {
        player_frame(data + 17 + header_len, len - 17 - header_len);
    } else {
        sp_server.broken = true;
    }
}

static void key_request(const uint8_t *data, size_t len)
{
    sp_server.key_requests++;
    if (len != 42) {
        sp_server.broken = true;
        return;
    }
    if (sp_server.silent) {
        return;
    }
    uint8_t reply[20] = {0};
    memcpy(reply, data + 36, 4); // the sequence
    if (sp_server.key_error >= 0) {
        reply[4] = (uint8_t)(sp_server.key_error >> 8);
        reply[5] = (uint8_t)sp_server.key_error;
        packet(AKA_SP_CMD_AUDIO_KEY_ERROR, reply, 6);
        return;
    }
    memset(reply + 4, 0x4b, 16);
    packet(AKA_SP_CMD_AUDIO_KEY, reply, sizeof(reply));
}

static void handle(uint8_t command, const uint8_t *data, size_t len)
{
    switch (command) {
    case AKA_SP_CMD_LOGIN: login(); break;
    case AKA_SP_CMD_MERCURY_REQUEST:
    case AKA_SP_CMD_MERCURY_SUBSCRIBE: mercury(command, data, len); break;
    case AKA_SP_CMD_AUDIO_KEY_REQUEST: key_request(data, len); break;
    case AKA_SP_CMD_PONG: sp_server.pongs++; break;
    default: sp_server.broken = true; break;
    }
}

static bool one_packet(void)
{
    if (!link.header_open) {
        if (link.in_len < 3) {
            return false;
        }
        memcpy(link.header, link.in, 3);
        aka_sp_shannon_nonce(&link.receive, link.received++);
        aka_sp_shannon_decrypt(&link.receive, link.header, 3);
        link.header_open = true;
    }
    const size_t size = (size_t)link.header[1] << 8 | link.header[2];
    if (link.in_len < 3 + size + 4) {
        return false;
    }
    static uint8_t body[70000];
    uint8_t mac[4];
    memcpy(body, link.in + 3, size);
    aka_sp_shannon_decrypt(&link.receive, body, size);
    aka_sp_shannon_finish(&link.receive, mac);
    if (memcmp(mac, link.in + 3 + size, 4) != 0) {
        sp_server.broken = true;
    }
    memmove(link.in, link.in + 3 + size + 4, link.in_len - 3 - size - 4);
    link.in_len -= 3 + size + 4;
    link.header_open = false;
    handle(link.header[0], body, size);
    return true;
}

static bool server_write(void *ctx, const void *data, size_t len)
{
    (void)ctx;
    if (!link.open || len > PIPE_BYTES - link.in_len) {
        return false;
    }
    memcpy(link.in + link.in_len, data, len);
    link.in_len += len;
    if (link.stage == WANT_HELLO) {
        hello();
    } else if (link.stage == WANT_PROOF) {
        proof();
    }
    while (link.stage == SECURE && one_packet()) {
    }
    return true;
}

static int server_read(void *ctx, void *data, size_t len, uint32_t timeout_ms)
{
    (void)ctx;
    (void)timeout_ms;
    if (!link.open) {
        return -1;
    }
    const size_t left = link.out_len - link.out_at;
    const size_t n = len < left ? len : left;
    memcpy(data, link.out + link.out_at, n);
    link.out_at += n;
    return (int)n;
}

void sp_server_connect(aka_sp_io_t *io)
{
    sp_server.connects++;
    link.open = true;
    link.stage = WANT_HELLO;
    link.in_len = link.out_len = link.out_at = 0;
    link.sent = link.received = 0;
    link.header_open = false;
    *io = (aka_sp_io_t){.write = server_write, .read = server_read};
}
