// Byte sources for what the HTTP source of ticket 041 cannot do: a file that is
// seeked in (by Range requests), and the formats it does not pass on (WAV,
// MP4, and raw L16, which is dressed up as WAV). Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

// ---------------- what the board (or a test) provides ----------------

typedef struct aka_dlna_get aka_dlna_get_t; // one GET under way

typedef struct {
    int status;     // of the last reply; 0: there was none
    int64_t total;  // bytes of the whole file; -1 if not said
    bool ranges;    // the server gives parts of it
    char type[64];  // Content-Type, parameters kept
} aka_dlna_answer_t;

// Asks for `url` from byte `from`, following redirects. NULL if there is no
// usable reply (a status other than 200, or 206 for the part asked for).
aka_dlna_get_t *aka_dlna_get_open(const char *url, uint64_t from, aka_dlna_answer_t *answer);
// Waits a few seconds at most. The bytes read, 0 at the end, -1 on an error.
int aka_dlna_get_read(aka_dlna_get_t *get, void *buffer, size_t len);
void aka_dlna_get_close(aka_dlna_get_t *get); // NULL is allowed
void *aka_dlna_get_alloc(size_t bytes);
void aka_dlna_get_release(void *memory);

// ---------------- the sources ----------------

// Called when the source is closed, in the task that closes it.
typedef void (*aka_dlna_source_closed_fn)(void *ctx);

// The file behind `url`. It is seekable if the server gives parts and says how
// long it is. ESP_ERR_NO_MEM, ESP_FAIL (`answer` says more).
esp_err_t aka_dlna_range_open(const char *url, aka_dlna_source_closed_fn closed, void *ctx,
                              aka_src_t **out, aka_dlna_answer_t *answer);

// "audio/L16;rate=48000;channels=2": false if `mime` is not L16, or one that
// cannot be played. Rate and channels default to 44100 and 2.
bool aka_dlna_l16_format(const char *mime, uint32_t *rate, unsigned *channels);
// The big-endian samples of `inner` as a WAV file. Takes over `inner`, which
// is closed with the result, or here without memory (then NULL).
aka_src_t *aka_dlna_l16_wrap(aka_src_t *inner, uint32_t rate, unsigned channels);
