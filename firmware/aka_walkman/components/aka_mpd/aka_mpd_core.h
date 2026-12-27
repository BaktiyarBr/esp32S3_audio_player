// What the MPD mode does: the connection and its retries, what the server is
// playing, the stream that is heard and the session. One task calls it. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_mpd_conn.h"
#include "aka_mpd_list.h"
#include "aka_session.h"
#include "aka_stream.h"

#define AKA_MPD_TAG "mpd"
#define AKA_MPD_SOURCE "mpd" // the session's name

#define AKA_MPD_RETRY_MS 10000    // between tries to connect
#define AKA_MPD_REFRESH_MS 10000  // a look at a quiet server: is it there
#define AKA_MPD_PENDING_MS 20000  // a wish that waited longer is forgotten
#define AKA_MPD_BROWSE_WAIT_MS 10000 // for the connection, then "failed"
#define AKA_MPD_OPEN_TIMEOUT_MS 15000 // of the stream
#define AKA_MPD_STREAM_RETRY_MS 2000
#define AKA_MPD_PLAYER_NEWS_MS 500    // for the player's event that says why it stopped
#define AKA_MPD_STREAM_TRIES 5
#define AKA_MPD_SERVER_BYTES 72 // setting mpd_server
#define AKA_MPD_PASSWORD_BYTES 64

typedef enum {
    AKA_MPD_OP_PLAY,
    AKA_MPD_OP_PLAY_POS, // value: queue position
    AKA_MPD_OP_PLAY_ID,  // value: song id
    AKA_MPD_OP_PAUSE,
    AKA_MPD_OP_STOP,
    AKA_MPD_OP_TOGGLE, // the player's play/pause key
    AKA_MPD_OP_NEXT,
    AKA_MPD_OP_PREV,
    AKA_MPD_OP_SEEK,  // value: milliseconds
    AKA_MPD_OP_CLEAR,
    AKA_MPD_OP_ADD,        // data: the path
    AKA_MPD_OP_PLAY_URI,   // data: the path
    AKA_MPD_OP_PLAY_ALBUM, // data: the query; value: index of the track
    AKA_MPD_OP_BROWSE,     // data: the query; value: the ticket
    AKA_MPD_OP_QUIT,       // the task's: the mode is being left
    AKA_MPD_OP_WAKE,       // connect again if the connection was let go
    AKA_MPD_OP_SERVER_CHANGED, // the setting mpd_server or mpd_password
    AKA_MPD_OP_STREAM_CHANGED, // the setting mpd_stream
    // What the player reports.
    AKA_MPD_OP_PLAYER_STARTED,
    AKA_MPD_OP_PLAYER_PAUSED,
    AKA_MPD_OP_PLAYER_FAILED,
} aka_mpd_op_t;

typedef struct {
    aka_mpd_op_t op;
    uint32_t value;
    uint32_t asked_ms;
    void *data; // from aka_mpd_port_alloc(); the core frees it
} aka_mpd_cmd_t;

// What the console and the screen may look at.
typedef struct {
    bool connected;
    bool listening; // what MPD plays is meant to be heard here
    aka_mpd_status_t status;
    aka_mpd_song_t song;
} aka_mpd_view_t;

// false: no memory. aka_mpd_core_end() gives it back.
bool aka_mpd_core_begin(void);
void aka_mpd_core_end(void);
// Takes over command->data.
void aka_mpd_core_command(const aka_mpd_cmd_t *command);
// Looks at the server, the stream and the player: a few times a second.
void aka_mpd_core_step(void);
// false once another source has the player: nothing to step until asked.
bool aka_mpd_core_awake(void);

// ---------------- what it needs: aka_mpd_rtos.c, or a fake ----------------

void *aka_mpd_port_alloc(size_t bytes); // PSRAM
void aka_mpd_port_free(void *memory);
// The settings mpd_server, mpd_stream and mpd_password.
void aka_mpd_port_settings(char server[AKA_MPD_SERVER_BYTES], char stream[AKA_STREAM_URL_MAX],
                           char password[AKA_MPD_PASSWORD_BYTES]);
void aka_mpd_port_wifi(bool wanted); // takes or gives back its hold, once
bool aka_mpd_port_wifi_up(void);
void aka_mpd_port_busy(bool on); // around a long reply: no modem sleep
// aka_player_play_src(), _stop(), _resume(), and whether the player holds
// anything.
esp_err_t aka_mpd_port_play(aka_src_t *src, const char *hint, const aka_session_info_t *info);
void aka_mpd_port_stop_player(void);
void aka_mpd_port_resume_player(void);
bool aka_mpd_port_player_busy(void);
// Publishes to the mode's session, which becomes the active one when it is made.
void aka_mpd_port_session(const aka_session_info_t *info);
void aka_mpd_port_session_end(void);
void aka_mpd_port_toast(const char *text);
void aka_mpd_port_view(const aka_mpd_view_t *view);
// The answer to the request `ticket`; `page` is NULL if it failed.
void aka_mpd_port_page(uint32_t ticket, const aka_mpd_page_t *page);
// The newest request's ticket: older ones are not worth fetching.
uint32_t aka_mpd_port_latest_ticket(void);
