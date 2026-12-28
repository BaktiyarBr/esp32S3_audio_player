// One audio file from the CDN as a byte source for the player: fetched in ranges
// into a cache in PSRAM by a task of its own, decrypted with the key the access
// point gave, the Spotify header in front of the Ogg stream left out. Seekable.
// Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_SP_CHUNK_BYTES (64 * 1024)
#define AKA_SP_CHUNKS 16      // 1 MB of cache: 25 s at 320 kbit/s
#define AKA_SP_CHUNKS_AHEAD 12
#define AKA_SP_OGG_AT 0xa7    // the Spotify header in front of the stream
#define AKA_SP_STARVE_MS 3000 // the longest one read waits
#define AKA_SP_KEY_BYTES 16

typedef struct aka_sp_audio aka_sp_audio_t;

typedef struct {
    // Bytes [offset, offset + len) of the file, as they are. *got may be short
    // only at the end; *total is the file's size. Runs in the fetch task.
    esp_err_t (*fetch)(void *ctx, uint64_t offset, uint8_t *out, size_t len, size_t *got,
                       uint64_t *total);
    void (*wait)(void *ctx, uint32_t ms);
    uint32_t (*now_ms)(void *ctx);
    bool (*quit)(void *ctx); // stop waiting for the first piece; NULL: never
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
    // The player closed the source, in its task. `ended`: the file was read to
    // its end; `starved`: it was waiting for data that did not come.
    void (*closed)(void *ctx, bool ended, bool starved);
    // The last user let go: `ctx` can go.
    void (*freed)(void *ctx);
    void *ctx;
} aka_sp_audio_io_t;

// Holds two references: the fetcher's and the source's. NULL without memory.
aka_sp_audio_t *aka_sp_audio_new(const aka_sp_audio_io_t *io,
                                 const uint8_t key[AKA_SP_KEY_BYTES]);

// Fetches one chunk if one is wanted; false if there was nothing to do.
bool aka_sp_audio_step(aka_sp_audio_t *audio);

// Waits for the start of the file. ESP_ERR_TIMEOUT, ESP_FAIL if it cannot be
// fetched, ESP_ERR_INVALID_RESPONSE if it does not decrypt to an Ogg stream:
// then the key is of no use.
esp_err_t aka_sp_audio_ready(aka_sp_audio_t *audio, uint32_t timeout_ms);

// The source, to hand to the player. Its close() is the source's reference.
aka_src_t *aka_sp_audio_src(aka_sp_audio_t *audio);

// Nobody will read any more: the fetcher ends. Safe to repeat.
void aka_sp_audio_stop(aka_sp_audio_t *audio);
bool aka_sp_audio_stopped(const aka_sp_audio_t *audio);
// Gives up a reference; the last one frees.
void aka_sp_audio_release(aka_sp_audio_t *audio);
