// Shared inside aka_lyrics. Everything but aka_lyrics_port.c is plain C, tested
// on the host.
#pragma once

#include <limits.h>

#include "aka_lyrics.h"
#include "aka_queue.h"
#include "aka_session.h"

#define AKA_LYRICS_TAG "lyrics"
#define AKA_LYRICS_WAIT_FOREVER UINT32_MAX
// The path of an audio file with its extension replaced by ".lrc".
#define AKA_LYRICS_PATH_EXTRA 8
#define AKA_LYRICS_REPORT_BYTES (AKA_LYRICS_LINE_BYTES + 128) // of the console's text

// ---------------- memory and text (aka_lyrics_text.c) ----------------

// PSRAM if there is room there.
void *aka_lyrics_alloc(size_t bytes);

// Text encodings, numbered as in ID3v2.
typedef enum {
    AKA_LYRICS_LATIN1 = 0,
    AKA_LYRICS_UTF16 = 1, // byte order from the mark
    AKA_LYRICS_UTF16BE = 2,
    AKA_LYRICS_UTF8 = 3,
} aka_lyrics_encoding_t;

// The bytes of a code unit.
size_t aka_lyrics_unit(aka_lyrics_encoding_t encoding);
// `len` bytes, up to a NUL if there is one, as terminated UTF-8 in `out`, which
// holds 2 * len + 1 bytes. Line breaks stay, other control characters become
// spaces, broken characters '?'. `*big_endian` carries the UTF-16 byte order
// from one string to the next one without a mark. Returns the length.
size_t aka_lyrics_decode(aka_lyrics_encoding_t encoding, const uint8_t *data, size_t len,
                         bool *big_endian, char *out);

// A line being put together, never more than AKA_LYRICS_LINE_CHARS characters.
typedef struct {
    char text[AKA_LYRICS_LINE_BYTES];
    size_t bytes;
    size_t chars;
} aka_lyrics_buffer_t;

void aka_lyrics_buffer_clear(aka_lyrics_buffer_t *buffer);
// Appends UTF-8; line breaks become spaces, spaces at the start are dropped.
void aka_lyrics_buffer_add(aka_lyrics_buffer_t *buffer, const char *text, size_t len);

// ---------------- building (aka_lyrics_doc.c) ----------------

typedef struct {
    aka_lyrics_t doc;
    size_t used;     // of the arena,
    size_t capacity; // of this many bytes
} aka_lyrics_builder_t;

// Room for `text_bytes` of line text. ESP_ERR_NO_MEM.
esp_err_t aka_lyrics_builder_init(aka_lyrics_builder_t *builder, size_t text_bytes);
// The line's text, without trailing spaces, kept in the arena; NULL when full.
const char *aka_lyrics_builder_text(aka_lyrics_builder_t *builder,
                                    const aka_lyrics_buffer_t *line);
// A line that shows `text`, which _text() returned. Full: dropped.
void aka_lyrics_builder_line(aka_lyrics_builder_t *builder, uint32_t ms, const char *text);
// Moves the result to *out: by time if synced. All zero if no line says anything.
void aka_lyrics_builder_finish(aka_lyrics_builder_t *builder, aka_lyrics_src_t src,
                               bool synced, aka_lyrics_t *out);
void aka_lyrics_builder_discard(aka_lyrics_builder_t *builder);
// Breaks unsynced lyrics into rows of AKA_LYRICS_COLUMNS. ESP_ERR_NO_MEM.
esp_err_t aka_lyrics_wrap(aka_lyrics_t *lyrics);

// ---------------- the sources ----------------

// The SYLT, else the USLT, of the ID3v2.3 or 2.4 tag at the start of the file;
// *out all zero without one. ESP_ERR_NO_MEM.
esp_err_t aka_lyrics_id3_load(const char *path, aka_lyrics_t *out);

// ---------------- what plays (aka_lyrics_service.c) ----------------

// What is too large for a stack, and for internal memory: in PSRAM.
typedef struct {
    aka_session_info_t session;           // under the lock
    aka_queue_entry_t entry;              // under the lock
    char path[AKA_QUEUE_PATH_MAX];        // the lyrics task's
    char followed[AKA_LYRICS_LINE_BYTES]; // the lyrics task's
    char report[AKA_LYRICS_REPORT_BYTES]; // the console task's
} aka_lyrics_scratch_t;

// Once, before the lyrics task starts. ESP_ERR_NO_MEM: there are no lyrics.
esp_err_t aka_lyrics_service_init(void);
// NULL before that.
aka_lyrics_scratch_t *aka_lyrics_scratch(void);

// Something about what plays may be different. `reload`: read the lyrics again
// even if the file is the same. Any task.
void aka_lyrics_changed(bool reload);
// Asks for a look at what plays; aka_lyrics_served() says when it was taken.
unsigned aka_lyrics_request(void);
bool aka_lyrics_served(unsigned ticket);
// One round of the lyrics task. Returns how long it may sleep, in milliseconds,
// unless it is woken, or AKA_LYRICS_WAIT_FOREVER.
uint32_t aka_lyrics_step(uint32_t now_ms);
// The console's text: source and number of lines, and the current line.
void aka_lyrics_report(char *out, size_t size);
void aka_lyrics_service_reset(void); // host tests

// ---------------- RTOS (aka_lyrics_port.c, faked by the host tests) ----------

void aka_lyrics_port_lock(void);
void aka_lyrics_port_unlock(void);
void aka_lyrics_port_wake(void); // the lyrics task
void aka_lyrics_port_sleep(uint32_t ms);
