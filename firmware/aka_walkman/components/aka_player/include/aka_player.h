// The local player: decodes files and streams into the audio engine. One task
// does the work; these calls hand it a command and return when it is done, so
// they may come from any task except that one (the transform). The queue is in
// aka_queue.h, the now-playing information in aka_session.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_queue.h"
#include "aka_session.h"
#include "aka_src.h"
#include "esp_err.h"

// ESP_ERR_NOT_FOUND, ESP_ERR_NOT_SUPPORTED, ...: why the file did not start.
// Plays this file only; the queue stays as it is.
esp_err_t aka_player_play(const char *path);
// From the first entry of the order of play. ESP_ERR_NOT_FOUND if it is empty.
esp_err_t aka_player_play_queue(void);
// A byte source of another component, through the same decode path. Takes over
// `src` (closed even on failure). `hint` as for aka_codec_open_src. `info`
// (NULL allowed) gives the source name, title, artist, album and cover.
esp_err_t aka_player_play_src(aka_src_t *src, const char *hint, const aka_session_info_t *info);

// pause, resume and seek return ESP_ERR_INVALID_STATE when nothing is loaded.
esp_err_t aka_player_pause(void); // fades out
esp_err_t aka_player_resume(void);
esp_err_t aka_player_toggle(void); // pause, resume, or play the queue
esp_err_t aka_player_stop(void);
esp_err_t aka_player_next(void); // ESP_ERR_NOT_FOUND with an empty queue
// Restarts the track if more than 3 s in, else the one before it.
esp_err_t aka_player_prev(void);
// In the current track. Past the end: on to the next one.
// ESP_ERR_NOT_SUPPORTED for a source that cannot seek.
esp_err_t aka_player_seek(uint32_t ms);

// On (the default), the next entry of the queue is opened before the current one
// ends and follows it without a gap if rate and bit depth are the same. Off,
// every track starts anew.
esp_err_t aka_player_set_gapless(bool on);

// Changes a block of stereo frames (two left-aligned int32_t each) before it
// enters the ring buffer: reads `n` frames of `in`, writes at most `out_max` to
// `out` (at least three times the largest `n`) and returns how many. It is
// called once with n == 0 at the end of a track, to hand out what it holds.
// Runs in the player task and must not call the player.
typedef size_t (*aka_player_transform_fn)(void *ctx, const int32_t *in, size_t n, int32_t *out,
                                          size_t out_max);
// One transform; NULL removes it.
esp_err_t aka_player_set_transform(aka_player_transform_fn fn, void *ctx);
