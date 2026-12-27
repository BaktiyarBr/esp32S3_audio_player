// Shared between aka_mpd_core.c (server and wishes) and aka_mpd_audio.c (the
// stream, the player and the session).
#pragma once

#include "aka_mpd_core.h"

#define AKA_MPD_SIZED(text) (int)sizeof(text), (text)

typedef enum {
    AKA_MPD_AUDIO_OFF,
    AKA_MPD_AUDIO_OPENING, // connecting and filling the buffer
    AKA_MPD_AUDIO_PLAYING,
    AKA_MPD_AUDIO_BUFFERING, // the buffer ran empty
    AKA_MPD_AUDIO_RETRY,     // the stream failed: again in a moment
} aka_mpd_audio_t;

typedef struct {
    // The server.
    aka_mpd_conn_t conn;
    bool dormant;  // another source has the player: no Wi-Fi, no connection
    bool known;    // `status` came over this connection
    bool toasted;  // "no connection" was shown since the last time there was one
    unsigned tries; // to connect since the last time
    uint32_t next_try;
    uint32_t refreshed; // when `status` came
    aka_mpd_status_t status;
    aka_mpd_song_t song;
    int logged_song; // the id of the last one logged
    // Wishes that wait for the connection.
    aka_mpd_cmd_t wish;
    bool has_wish;
    aka_mpd_cmd_t browse;
    bool has_browse;
    // The sound.
    bool listening; // what MPD plays is meant to be heard here
    bool held;      // the player was paused under us; the stream stays
    bool errored;   // the player met an error
    bool ending;    // the player let the source go, why is not known yet
    uint32_t ending_since;
    aka_mpd_audio_t audio;
    uint32_t audio_since;
    uint32_t wanted_at; // when the sound was asked for
    bool sounded;       // since then
    unsigned failures;  // of the stream, in a row
    unsigned generation; // of the source that counts
    aka_stream_t *stream;
    aka_stream_info_t info; // of the stream, at the last look
    aka_session_info_t session;
    bool announced; // there is a session
    aka_mpd_view_t view;
    aka_mpd_page_t page; // being read
} aka_mpd_core_t;

// NULL outside aka_mpd_core_begin() .. _end(). The task's.
extern aka_mpd_core_t *aka_mpd_core;

// The stream follows what the server does and what is listened to.
void aka_mpd_audio_step(void);
// Lets go of the stream and, if it is ours, of the player.
void aka_mpd_audio_drop(void);
// The sound is wanted from now on.
void aka_mpd_audio_listen(void);
// Another source has the player: everything here is let go. false: it does not.
bool aka_mpd_audio_gave_way(void);
// Tells the session and the view how things stand.
void aka_mpd_publish(void);
// Logs "mpd: error <reason>" and shows it.
void aka_mpd_report(const char *reason);
// Another source has taken over: forgets the server until a user asks again.
void aka_mpd_yield(void);
