// Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_mpd_conn.h"

#define PASSWORD_LINE_BYTES 160
#define IDLE_LINES_A_CALL 32

void aka_mpd_conn_close(aka_mpd_conn_t *conn)
{
    if (conn->open) {
        aka_mpd_port_close();
    }
    conn->open = false;
    conn->idling = false;
    conn->have = 0;
    conn->at = 0;
    conn->length = 0;
}

static aka_mpd_result_t lost(aka_mpd_conn_t *conn)
{
    aka_mpd_conn_close(conn);
    return AKA_MPD_LOST;
}

// Moves bytes of `input` into `line`. true: a whole line is there.
static bool take(aka_mpd_conn_t *conn)
{
    while (conn->at < conn->have) {
        const char c = conn->input[conn->at++];
        if (c == '\n') {
            conn->line[conn->length] = '\0';
            conn->length = 0;
            return true;
        }
        if (c != '\r' && conn->length + 1 < sizeof(conn->line)) {
            conn->line[conn->length++] = c;
        }
    }
    return false;
}

// 1: a line; 0: none within `wait_ms` of silence; -1: lost. A part of a line is
// kept for the next call.
static int read_line(aka_mpd_conn_t *conn, uint32_t wait_ms)
{
    const uint32_t since = aka_mpd_port_now_ms();
    for (;;) {
        if (take(conn)) {
            return 1;
        }
        const int got = aka_mpd_port_recv(conn->input, sizeof(conn->input), wait_ms);
        if (got < 0) {
            return -1;
        }
        if (got == 0) {
            return 0;
        }
        conn->have = (size_t)got;
        conn->at = 0;
        // A server that sends a byte now and then must not hold the task.
        if (aka_mpd_port_now_ms() - since > AKA_MPD_LINE_MS_MAX) {
            return -1;
        }
    }
}

// The reply up to its OK or ACK.
static aka_mpd_result_t reply(aka_mpd_conn_t *conn, aka_mpd_pair_fn pair, void *ctx)
{
    const uint32_t since = aka_mpd_port_now_ms();
    for (;;) {
        if (aka_mpd_port_quitting() || aka_mpd_port_now_ms() - since > AKA_MPD_REPLY_MS_MAX
            || read_line(conn, AKA_MPD_REPLY_MS) != 1) {
            return lost(conn);
        }
        const char *key = NULL;
        const char *value = NULL;
        switch (aka_mpd_line(conn->line, &key, &value)) {
        case AKA_MPD_LINE_OK: return AKA_MPD_OK;
        case AKA_MPD_LINE_ACK:
            aka_mpd_copy(conn->error, sizeof(conn->error), aka_mpd_ack_text(conn->line));
            return AKA_MPD_ACK;
        case AKA_MPD_LINE_PAIR:
            if (pair != NULL) {
                pair(ctx, key, value);
            }
            break;
        default: break;
        }
    }
}

static aka_mpd_result_t send_line(aka_mpd_conn_t *conn, const char *line)
{
    if (!conn->open || !aka_mpd_port_send(line, strlen(line))) {
        return lost(conn);
    }
    return AKA_MPD_OK;
}

// Ends an idle: the server answers with what has changed, then OK.
static aka_mpd_result_t noidle(aka_mpd_conn_t *conn)
{
    if (!conn->idling) {
        return conn->open ? AKA_MPD_OK : AKA_MPD_LOST;
    }
    conn->idling = false;
    const aka_mpd_result_t sent = send_line(conn, "noidle\n");
    return sent == AKA_MPD_OK ? reply(conn, NULL, NULL) : sent;
}

aka_mpd_result_t aka_mpd_conn_run(aka_mpd_conn_t *conn, const char *command, aka_mpd_pair_fn pair,
                                  void *ctx)
{
    conn->error[0] = '\0';
    aka_mpd_result_t result = noidle(conn);
    if (result == AKA_MPD_OK) {
        result = send_line(conn, command);
    }
    return result == AKA_MPD_OK ? reply(conn, pair, ctx) : result;
}

static aka_mpd_result_t send_password(aka_mpd_conn_t *conn, const char *password)
{
    char line[PASSWORD_LINE_BYTES];
    const char *args[] = {password};
    aka_mpd_result_t result = AKA_MPD_ACK;
    if (aka_mpd_command(line, sizeof(line), "password", args, 1, NULL)) {
        result = aka_mpd_conn_run(conn, line, NULL, NULL);
    } else {
        snprintf(conn->error, sizeof(conn->error), "password too long");
    }
    volatile char *wipe = line;
    for (size_t i = 0; i < sizeof(line); i++) {
        wipe[i] = '\0';
    }
    return result;
}

aka_mpd_result_t aka_mpd_conn_open(aka_mpd_conn_t *conn, const char *host, uint16_t port,
                                   const char *password)
{
    aka_mpd_conn_close(conn);
    conn->error[0] = '\0';
    conn->version[0] = '\0';
    if (!aka_mpd_port_connect(host, port, AKA_MPD_CONNECT_MS)) {
        return AKA_MPD_LOST;
    }
    conn->open = true;
    if (read_line(conn, AKA_MPD_REPLY_MS) != 1
        || !aka_mpd_greeting(conn->line, conn->version, sizeof(conn->version))) {
        return lost(conn);
    }
    if (password[0] == '\0') {
        return AKA_MPD_OK;
    }
    const aka_mpd_result_t result = send_password(conn, password);
    if (result != AKA_MPD_OK) {
        aka_mpd_conn_close(conn);
    }
    return result;
}

aka_mpd_result_t aka_mpd_conn_idle(aka_mpd_conn_t *conn)
{
    if (conn->idling) {
        return AKA_MPD_OK;
    }
    const aka_mpd_result_t result = send_line(conn,
                                              "idle database playlist player mixer options\n");
    conn->idling = result == AKA_MPD_OK;
    return result;
}

bool aka_mpd_conn_changed(aka_mpd_conn_t *conn)
{
    // A few lines a call: a server that never ends its answer holds nothing up.
    for (int lines = 0; conn->idling; lines++) {
        if (lines >= IDLE_LINES_A_CALL) {
            return false;
        }
        const int got = read_line(conn, 0);
        if (got == 0) {
            return false;
        }
        if (got < 0) {
            aka_mpd_conn_close(conn);
            return true;
        }
        const char *key = NULL;
        const char *value = NULL;
        const aka_mpd_line_t kind = aka_mpd_line(conn->line, &key, &value);
        if (kind == AKA_MPD_LINE_ACK) {
            aka_mpd_conn_close(conn); // idle refused: nothing to go on with
            return true;
        }
        if (kind == AKA_MPD_LINE_OK) {
            conn->idling = false;
        }
    }
    return true;
}
