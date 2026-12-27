// The lyrics of the file that is heard: finds out which it is, reads them when
// it changes, and answers what is sung now. One task runs aka_lyrics_step();
// the lock keeps its readers out while the lyrics are exchanged. Plain C, tested
// on the host.
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_lyrics_priv.h"
#include "aka_player.h"
#include "esp_log.h"

#define LOCAL_SOURCE "local" // the player's session (aka_session.h)
#define CHECK_MS 1000        // watched: the path is asked again, an event may be lost
#define WATCHED_MS 30
#define FOLLOW_MS 200 // synced lyrics that play unwatched: for the log

// Behind the lock.
static struct {
    aka_lyrics_t doc;
    char path[AKA_QUEUE_PATH_MAX]; // whose `doc` is, "": nothing plays
    bool loading;
    uint32_t serial;
    // Where the track that is heard begins in its file, and the title and length
    // it had when that was looked up, which tell the track from others. The
    // title of a long file name is cut before the track number.
    bool cue_known;
    uint32_t cue_start_ms;
    uint32_t cue_duration_ms;
    char cue_title[AKA_SESSION_TEXT_MAX];
} now;

static aka_lyrics_scratch_t *scratch; // set once, at init

static atomic_uint asked;
static atomic_uint answered;
static atomic_bool stale;
static _Atomic(aka_lyrics_watch_fn) watcher;

// The lyrics task's.
static uint32_t checked_ms;
static int logged_line = -1;
static uint32_t logged_serial;

esp_err_t aka_lyrics_service_init(void)
{
    if (scratch == NULL) {
        scratch = aka_lyrics_alloc(sizeof(*scratch));
    }
    return scratch != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

aka_lyrics_scratch_t *aka_lyrics_scratch(void)
{
    return scratch;
}

void aka_lyrics_changed(bool reload)
{
    if (reload) {
        atomic_store(&stale, true);
    }
    (void)aka_lyrics_request();
}

unsigned aka_lyrics_request(void)
{
    const unsigned ticket = atomic_fetch_add(&asked, 1) + 1;
    aka_lyrics_port_wake();
    return ticket;
}

bool aka_lyrics_served(unsigned ticket)
{
    return (int)(atomic_load(&answered) - ticket) >= 0;
}

void aka_lyrics_watch(aka_lyrics_watch_fn fn)
{
    atomic_store(&watcher, fn);
    aka_lyrics_port_wake();
}

// Lock held. 0 unless the track that is heard is a CUE track of `now.path`.
// Looked up when another track or file is heard, not on every look: the queue
// may change under a track that plays, and moves on before the next is heard.
static uint32_t cue_start_of(const aka_session_info_t *heard)
{
    aka_queue_entry_t *const entry = &scratch->entry;
    if (!now.cue_known || heard->duration_ms != now.cue_duration_ms
        || strcmp(heard->title, now.cue_title) != 0) {
        const int index = aka_queue_current();
        const bool part = index >= 0 && aka_queue_get((size_t)index, entry) == ESP_OK
                          && entry->cue_track != 0 && strcmp(entry->path, now.path) == 0;
        now.cue_start_ms = part ? entry->start_ms : 0;
        snprintf(now.cue_title, sizeof(now.cue_title), "%s", heard->title);
        now.cue_duration_ms = heard->duration_ms;
        now.cue_known = true;
    }
    return now.cue_start_ms;
}

void aka_lyrics_lock(aka_lyrics_view_t *view)
{
    static const aka_lyrics_t none;
    aka_lyrics_port_lock();
    *view = (aka_lyrics_view_t){.lyrics = &none, .serial = now.serial, .line = -1};
    if (scratch == NULL) {
        return;
    }
    aka_session_info_t *const session = &scratch->session;
    if (aka_session_info(session) != ESP_OK || session->state == AKA_SESSION_STOPPED
        || strcmp(session->source, LOCAL_SOURCE) != 0) {
        return;
    }
    view->lyrics = &now.doc;
    view->loading = now.loading;
    view->playing = session->state == AKA_SESSION_PLAYING;
    view->position_ms = session->position_ms > AKA_LYRICS_OUTPUT_DELAY_MS
                            ? session->position_ms - AKA_LYRICS_OUTPUT_DELAY_MS
                            : 0;
    view->duration_ms = session->duration_ms;
    if (now.doc.synced) {
        // The lyrics have the times of the file, of which a CUE track is a part.
        view->line =
            aka_lyrics_line_at(&now.doc, view->position_ms + cue_start_of(session));
    }
}

void aka_lyrics_unlock(void)
{
    aka_lyrics_port_unlock();
}

// Puts `doc` in place of what was there, which is freed.
static void exchange(const aka_lyrics_t *doc, const char *path, bool loading)
{
    aka_lyrics_port_lock();
    aka_lyrics_t old = now.doc;
    now.doc = *doc;
    snprintf(now.path, sizeof(now.path), "%s", path);
    now.loading = loading;
    now.cue_known = false;
    now.serial++;
    aka_lyrics_port_unlock();
    aka_lyrics_free(&old);
}

// Reads the lyrics of what plays, if it is another file than before or `reload`.
static void refresh(bool reload)
{
    static const aka_lyrics_t none;
    char *const path = scratch->path;
    if (aka_player_current_path(path, sizeof(scratch->path)) != ESP_OK) {
        path[0] = '\0';
    }
    const bool same = strcmp(path, now.path) == 0; // only this task writes it
    if (same && (!reload || path[0] == '\0')) {
        return;
    }
    if (!same) {
        exchange(&none, path, path[0] != '\0'); // not the last file's meanwhile
    }
    aka_lyrics_port_lock();
    now.cue_known = false; // a track has started, if only the same file again
    aka_lyrics_port_unlock();
    if (path[0] == '\0') {
        return;
    }
    aka_lyrics_t doc = {0};
    const esp_err_t err = aka_lyrics_load(path, &doc);
    if (err != ESP_OK) {
        ESP_LOGW(AKA_LYRICS_TAG, "not loaded rc=%s", esp_err_to_name(err));
    }
    exchange(&doc, path, false);
    ESP_LOGI(AKA_LYRICS_TAG, "loaded src=%s lines=%u", aka_lyrics_src_name(doc.src),
             (unsigned)doc.count);
}

// Logs each line of synced lyrics as it is reached. True while more of them are
// to come by themselves.
static bool follow(void)
{
    char *const text = scratch->followed;
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    const bool following = view.lyrics->synced && view.lyrics->count > 0;
    const bool new_line = following && view.line >= 0
                          && (view.line != logged_line || view.serial != logged_serial);
    uint32_t ms = 0;
    size_t count = 0;
    if (new_line) {
        logged_line = view.line;
        logged_serial = view.serial;
        ms = view.lyrics->lines[view.line].ms;
        count = view.lyrics->count;
        snprintf(text, sizeof(scratch->followed), "%s", view.lyrics->lines[view.line].text);
    }
    aka_lyrics_unlock();
    if (new_line) {
        ESP_LOGI(AKA_LYRICS_TAG, "line=%d/%u ms=%" PRIu32 " text=%s", logged_line + 1,
                 (unsigned)count, ms, text);
    }
    return following && view.playing;
}

uint32_t aka_lyrics_step(uint32_t now_ms)
{
    const unsigned ticket = atomic_load(&asked);
    const bool reload = atomic_exchange(&stale, false);
    const aka_lyrics_watch_fn watch = atomic_load(&watcher);
    const bool check_due = watch != NULL && now_ms - checked_ms >= CHECK_MS;
    if (reload || ticket != atomic_load(&answered) || check_due) {
        refresh(reload);
        checked_ms = now_ms;
        atomic_store(&answered, ticket);
    }
    const bool following = follow();
    if (watch != NULL) {
        watch();
        return WATCHED_MS;
    }
    return following ? FOLLOW_MS : AKA_LYRICS_WAIT_FOREVER;
}

void aka_lyrics_report(char *out, size_t size)
{
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    const aka_lyrics_t *lyrics = view.lyrics;
    const int used = snprintf(out, size, "lyrics: src=%s lines=%u\n",
                              aka_lyrics_src_name(lyrics->src), (unsigned)lyrics->count);
    if (view.line >= 0 && used > 0 && (size_t)used < size) {
        snprintf(out + used, size - (size_t)used, "lyrics: line=%d ms=%" PRIu32 " text=%s\n",
                 view.line + 1, lyrics->lines[view.line].ms, lyrics->lines[view.line].text);
    }
    aka_lyrics_unlock();
}

void aka_lyrics_service_reset(void)
{
    static const aka_lyrics_t none;
    exchange(&none, "", false);
    atomic_store(&asked, 0);
    atomic_store(&answered, 0);
    atomic_store(&stale, false);
    atomic_store(&watcher, NULL);
    checked_ms = 0;
    logged_line = -1;
    logged_serial = 0;
}
