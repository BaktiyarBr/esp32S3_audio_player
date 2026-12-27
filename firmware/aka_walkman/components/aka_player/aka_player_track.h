// One open track: a decoder, the part of its stream that belongs to the entry,
// and stereo frames out of it. Also the player's way to the output, which is the
// audio engine for PCM and aka_dsd's DoP output in front of it for DSD.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_codec.h"
#include "aka_queue.h"

typedef struct {
    aka_codec_t *codec; // NULL: none open
    aka_codec_info_t info;
    bool seekable;
    char path[AKA_QUEUE_PATH_MAX]; // of the file, empty for a byte source
    uint32_t serial;               // of this opening, never 0
    uint64_t first; // source frames: where the entry starts,
    uint64_t end;   // where it stops (0: with the stream),
    uint64_t next;  // the next one that will be handed out,
    uint64_t skip;  // and how many to drop before that, after a seek
} aka_player_track_t;

// The entry's file, at the entry's start.
esp_err_t aka_player_track_open(aka_player_track_t *track, const aka_queue_entry_t *entry);
// A byte source; takes it over, also on failure.
esp_err_t aka_player_track_open_src(aka_player_track_t *track, aka_src_t *src,
                                    const char *hint);
// Safe on a track that is not open.
void aka_player_track_close(aka_player_track_t *track);

// Up to AKA_PLAYER_CHUNK_FRAMES stereo frames; a mono track is doubled.
// `*done` at the end of the entry. `*got` frames are valid with every result.
esp_err_t aka_player_track_read(aka_player_track_t *track, int32_t *frames, size_t *got,
                                bool *done);
// To `ms` from the start of the entry.
esp_err_t aka_player_track_seek(aka_player_track_t *track, uint32_t ms);
// Length of the entry, 0 if unknown.
uint32_t aka_player_track_duration_ms(const aka_player_track_t *track);

// The frames of such a track are DoP words: nothing may do maths on them.
bool aka_player_is_dsd(const aka_codec_info_t *info);
// Opens the audio engine for the track's format. ESP_ERR_NOT_SUPPORTED for a
// format that cannot be played.
esp_err_t aka_player_output_open(const aka_codec_info_t *info);
// The bit depth the output gets for the track.
int aka_player_output_bits(const aka_codec_info_t *info);

// As aka_audio_write() (without waiting), _pause() and _flush(), and close(),
// which plays out what is buffered, for the output that was opened last.
esp_err_t aka_player_output_write(const int32_t *frames, size_t n);
esp_err_t aka_player_output_pause(bool pause);
esp_err_t aka_player_output_flush(void);
esp_err_t aka_player_output_close(void);
