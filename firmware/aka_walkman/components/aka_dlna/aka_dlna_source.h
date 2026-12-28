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

#define AKA_DLNA_GET_STALLED (-2)

typedef struct aka_dlna_get aka_dlna_get_t; // one GET under way

typedef struct {
    int status;     // of the last reply; 0: there was none
    int64_t total;  // bytes of the whole file; -1 if not said
    bool ranges;    // the server gives parts of it
    char type[64];  // Content-Type, parameters kept
} aka_dlna_answer_t;

// Asks for `url` from byte `from`, following redirects, and waits `wait_ms` at
// most (and a few seconds in any case) for the head. NULL if there is no usable
// reply (a status other than 200, or 206 for the part asked for).
aka_dlna_get_t *aka_dlna_get_open(const char *url, uint64_t from, uint32_t wait_ms,
                                  aka_dlna_answer_t *answer);
// Waits `wait_ms` at most (and a few seconds in any case). The bytes read,
// which may be fewer than asked for; 0 at the end; -1 on an error;
// AKA_DLNA_GET_STALLED if nothing came.
int aka_dlna_get_read(aka_dlna_get_t *get, void *buffer, size_t len, uint32_t wait_ms);
uint32_t aka_dlna_get_now_ms(void);
// Data has come: the calling task is at work, not stuck (the task watchdog).
void aka_dlna_get_alive(void);
// Steps over `len` bytes that are there already, without waiting. false: not
// that many are.
bool aka_dlna_get_skip(aka_dlna_get_t *get, size_t len);
void aka_dlna_get_close(aka_dlna_get_t *get); // NULL is allowed
void *aka_dlna_get_alloc(size_t bytes);
void aka_dlna_get_release(void *memory);

// ---------------- the sources ----------------

// Called when the source is closed, in the task that closes it.
typedef void (*aka_dlna_source_closed_fn)(void *ctx);

// How long the reader of such a source may be kept waiting. The player's task
// reads it, and many reads in a row can be one step of its loop, which the
// watchdog times (an MP4 file's whole index, say). So data that comes counts as
// a sign of life, and without any the reader waits no longer than this credit.
// Data gives the credit back at the rate of the second figure: a server much
// slower than that ends the song.
#define AKA_DLNA_WAIT_CREDIT_MS 4000u
#define AKA_DLNA_BYTES_PER_WAIT_MS 32u

// One call to the player that opens or seeks can read without end: a server can
// send a header that goes on for ever, and data is a sign of life. Between these
// two, the ranged source gives up after `ms`, or when give_up says so. Set by the
// task that makes the call, read by the player's task while that one waits.
void aka_dlna_source_limit(uint32_t ms, bool (*give_up)(void *ctx), void *ctx);
void aka_dlna_source_unlimit(void);

// The file behind `url`. It is seekable if the server gives parts and says how
// long it is. ESP_ERR_NO_MEM, ESP_FAIL (`answer` says more).
esp_err_t aka_dlna_range_open(const char *url, aka_dlna_source_closed_fn closed, void *ctx,
                              aka_src_t **out, aka_dlna_answer_t *answer);

// The same file, read whole into memory first, for a server that gives no parts
// and so cannot be seeked in. `give_up` is asked between the reads.
// ESP_ERR_NO_MEM, ESP_ERR_INVALID_SIZE (no length, or more than `max`),
// ESP_ERR_TIMEOUT (given up, or too slow), ESP_FAIL.
esp_err_t aka_dlna_copy_open(const char *url, size_t max, bool (*give_up)(void *ctx),
                             void *give_up_ctx,
                             aka_dlna_source_closed_fn closed, void *ctx, aka_src_t **out);

// "audio/L16;rate=48000;channels=2": false if `mime` is not L16, or one that
// cannot be played. Rate and channels default to 44100 and 2.
bool aka_dlna_l16_format(const char *mime, uint32_t *rate, unsigned *channels);
// The big-endian samples of `inner` as a WAV file. Takes over `inner`, which
// is closed with the result, or here without memory (then NULL).
aka_src_t *aka_dlna_l16_wrap(aka_src_t *inner, uint32_t rate, unsigned channels);
