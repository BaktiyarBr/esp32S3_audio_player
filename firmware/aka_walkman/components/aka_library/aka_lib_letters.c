// Jumping from letter to letter in an alphabetical list. Where each letter
// begins is listed once, when the index is loaded, so that a jump reads none of
// the names in between.
#include <string.h>

#include "aka_lib_priv.h"

#define CYRILLIC_FIRST 0x400
#define CYRILLIC_SMALL_A 0x430
#define CYRILLIC_SMALL_IO 0x450 // the small letters that are not from a to ya
#define CYRILLIC_END 0x460
#define CAPITAL_STEP 0x20
#define CAPITAL_IO_STEP 0x50
#define OTHER '#'       // digits, signs and the scripts the screen cannot draw
#define GENRE_BYTES 16  // of a genre's name: more than its first character takes

// Entries from `start` on are under `letter`, up to where the next one starts.
typedef struct {
    uint32_t start;
    uint32_t letter; // a code point below 0x800
} run_t;

// The letter of a name, by the key it sorts by.
static uint32_t letter_of(const char *key)
{
    const uint8_t *p = (const uint8_t *)key;
    if (p[0] >= 'a' && p[0] <= 'z') {
        return (uint32_t)p[0] - 'a' + 'A';
    }
    if ((p[0] & 0xe0) != 0xc0 || (p[1] & 0xc0) != 0x80) {
        return OTHER;
    }
    const uint32_t code = (uint32_t)(p[0] & 0x1f) << 6 | (p[1] & 0x3f);
    if (code < CYRILLIC_FIRST || code >= CYRILLIC_END) {
        return OTHER;
    }
    if (code >= CYRILLIC_SMALL_IO) {
        return code - CAPITAL_IO_STEP;
    }
    return code >= CYRILLIC_SMALL_A ? code - CAPITAL_STEP : code;
}

static uint32_t artist_letter(const aka_lib_index_t *index, uint32_t id)
{
    return letter_of(aka_lib_skip_the(index->folded + index->artist_folded[id]));
}

static uint32_t album_letter(const aka_lib_index_t *index, uint32_t id)
{
    return letter_of(aka_lib_skip_the(index->folded + index->album_folded[id]));
}

// Genres sort with their "The ".
static uint32_t genre_letter(const aka_lib_index_t *index, uint32_t id)
{
    char name[GENRE_BYTES];
    char folded[GENRE_BYTES];
    aka_lib_copy_text(name, sizeof(name), index->pool + index->genres[id].name);
    aka_lib_fold(folded, name);
    return letter_of(folded);
}

static const run_t *runs_of(const aka_lib_vec_t *runs)
{
    return (const run_t *)runs->data;
}

static uint32_t run_count(const aka_lib_vec_t *runs)
{
    return (uint32_t)(runs->used / sizeof(run_t));
}

// Notes that entry `at` is under `letter`; false when there is no memory.
static bool note(aka_lib_vec_t *runs, uint32_t at, uint32_t letter)
{
    const uint32_t count = run_count(runs);
    if (count > 0 && runs_of(runs)[count - 1].letter == letter) {
        return true;
    }
    run_t *run = aka_lib_vec_add(runs, sizeof(*run));
    if (run != NULL) {
        *run = (run_t){.start = at, .letter = letter};
    }
    return run != NULL;
}

// The letters of a whole table.
static bool list(aka_lib_index_t *index, aka_lib_vec_t *runs, uint32_t count,
                 uint32_t (*letter)(const aka_lib_index_t *index, uint32_t id))
{
    for (uint32_t i = 0; i < count; i++) {
        if (!note(runs, i, letter(index, i))) {
            return false;
        }
    }
    index->memory_bytes += runs->capacity;
    return true;
}

esp_err_t aka_lib_make_letters(aka_lib_index_t *index)
{
    const aka_lib_header_t *h = index->header;
    const bool ok = list(index, &index->artist_letters, h->artist_count, artist_letter)
                    && list(index, &index->album_letters, h->album_count, album_letter)
                    && list(index, &index->genre_letters, h->genre_count, genre_letter);
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

// The run that entry `at` is in; there is at least one run.
static uint32_t run_at(const aka_lib_vec_t *runs, uint32_t at)
{
    uint32_t low = 0;
    uint32_t high = run_count(runs);
    while (high - low > 1) {
        const uint32_t middle = low + (high - low) / 2;
        if (runs_of(runs)[middle].start <= at) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

// The run next to `run` on the side of `step`, or `run` itself at an end.
static uint32_t beside(const aka_lib_vec_t *runs, uint32_t run, int step)
{
    if (step > 0 && run + 1 < run_count(runs)) {
        return run + 1;
    }
    return step < 0 && run > 0 ? run - 1 : run;
}

// A jump in a list of `count` entries whose letters are `runs`.
static esp_err_t jump(const aka_lib_vec_t *runs, uint32_t count, size_t at, int step,
                      aka_library_letter_t *out)
{
    if (count == 0 || run_count(runs) == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    const uint32_t from = at < count ? (uint32_t)at : count - 1;
    const uint32_t here = run_at(runs, from);
    const uint32_t there = beside(runs, here, step);
    const uint32_t letter = runs_of(runs)[there].letter;
    out->index = runs_of(runs)[there].start;
    if (letter < 0x80) {
        out->letter[0] = (char)letter;
    } else {
        out->letter[0] = (char)(0xc0 | letter >> 6);
        out->letter[1] = (char)(0x80 | (letter & 0x3f));
    }
    return ESP_OK;
}

// Every track, in the order of the albums: a track is under its album's letter.
static esp_err_t jump_in_tracks(const aka_lib_index_t *index, size_t at, int step,
                                aka_library_letter_t *out)
{
    const uint32_t tracks = index->header->track_count;
    if (tracks == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    at = at < tracks ? at : tracks - 1;
    const uint32_t album = index->tracks[at].album;
    const esp_err_t err = jump(&index->album_letters, index->header->album_count, album, step, out);
    if (err == ESP_OK) {
        out->index = index->albums[out->index].first;
    }
    return err;
}

// The albums of the artist `text` are a list of their own.
static esp_err_t jump_in_albums_of(const aka_lib_index_t *index, const char *text, size_t at,
                                   int step, aka_library_letter_t *out)
{
    char *needle = aka_lib_alloc(strlen(text) + 1);
    if (needle == NULL) {
        return ESP_ERR_NO_MEM;
    }
    aka_lib_fold(needle, text);
    uint8_t *theirs = aka_lib_albums_by(index, needle);
    aka_lib_vec_t runs = {0};
    uint32_t count = 0;
    bool ok = theirs != NULL;
    for (uint32_t i = 0; ok && i < index->header->album_count; i++) {
        if (theirs[i]) {
            ok = note(&runs, count++, album_letter(index, i));
        }
    }
    const esp_err_t err = ok ? jump(&runs, count, at, step, out) : ESP_ERR_NO_MEM;
    aka_lib_vec_free(&runs);
    aka_lib_free(theirs);
    aka_lib_free(needle);
    return err;
}

esp_err_t aka_lib_run_letter(const aka_lib_index_t *index, const aka_library_query_t *query,
                             size_t at, int step, aka_library_letter_t *out)
{
    const aka_lib_header_t *h = index->header;
    *out = (aka_library_letter_t){0};
    switch (query->kind) {
    case AKA_LIBRARY_ARTISTS: return jump(&index->artist_letters, h->artist_count, at, step, out);
    case AKA_LIBRARY_ALBUMS:
        return query->text != NULL ? jump_in_albums_of(index, query->text, at, step, out)
                                   : jump(&index->album_letters, h->album_count, at, step, out);
    case AKA_LIBRARY_GENRES: return jump(&index->genre_letters, h->genre_count, at, step, out);
    case AKA_LIBRARY_SEARCH:
        // Search results have no letters.
        return query->text != NULL && query->text[0] == '\0' ? jump_in_tracks(index, at, step, out)
                                                             : ESP_ERR_NOT_SUPPORTED;
    default: return ESP_ERR_NOT_SUPPORTED;
    }
}
