// What is saved of the playback: the queue (queue.txt), the track and where in
// it. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_session.h"
#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "esp_log.h"

#define TAG AKA_SETTINGS_TAG
#define SAVE_EVERY_MS 10000
#define LOCAL_SOURCE "local"
#define NO_TRACK (-2)

_Static_assert(AKA_QUEUE_PATH_MAX - 1 <= AKA_SETTING_STRING_MAX, "a path does not fit");
AKA_SETTING(path, STRING, "", 0, AKA_QUEUE_PATH_MAX - 1, 0); // of the track
AKA_SETTING(track, INT, -1, -1, AKA_SETTINGS_QUEUE_SAVED_MAX - 1, 0); // in queue.txt
AKA_SETTING(pos_ms, INT, 0, 0, INT32_MAX, 0);
AKA_SETTING(cue, INT, 0, 0, UINT16_MAX, 0); // of a CUE entry: number, start, end
AKA_SETTING(start_ms, INT, 0, 0, INT32_MAX, 0);
AKA_SETTING(end_ms, INT, 0, 0, INT32_MAX, 0);

// What tells one entry from another.
typedef struct {
    char path[AKA_QUEUE_PATH_MAX];
    uint16_t cue_track;
    uint32_t start_ms;
} identity_t;

// The file outside the queue that was started last, empty if there is none.
// Behind the PLAYING lock.
static char file_path[AKA_QUEUE_PATH_MAX];

// Behind the STATE lock.
static struct {
    identity_t saved; // the track that was saved last,
    identity_t seen;  // the one at the last tick,
    identity_t stable; // and the last one that was there at two ticks
    int saved_index;   // of `saved` in queue.txt
    bool complete;     // NVS holds all of `saved`
    aka_session_state_t last_state;
    bool queue_seen;    // the queue had entries since boot
    bool queue_written; // and `queue_hash` is what the file holds
    uint32_t queue_hash;
    size_t queue_first; // of the part that is saved
    uint32_t saved_ms;
    bool stopped;       // after a factory reset
} state;

static aka_queue_entry_t playing;  // scratch of the state lock, not on the stack
static aka_session_info_t session; // likewise

void aka_settings_file_started(const char *path)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_PLAYING);
    const bool fits = path != NULL && strlen(path) < sizeof(file_path);
    snprintf(file_path, sizeof(file_path), "%s", fits ? path : "");
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_PLAYING);
}

// The loaded track into `playing`: the queue's current entry, else the file
// that was started outside it. Returns its index in the queue, -1 for a file,
// NO_TRACK if there is neither.
static int read_playing(void)
{
    const int current = aka_queue_current();
    if (current >= 0 && aka_queue_get((size_t)current, &playing) == ESP_OK) {
        aka_settings_file_started(NULL); // the queue has taken over
        return current;
    }
    playing = (aka_queue_entry_t){0};
    aka_settings_port_lock(AKA_SETTINGS_LOCK_PLAYING);
    memcpy(playing.path, file_path, sizeof(playing.path));
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_PLAYING);
    return playing.path[0] != '\0' ? -1 : NO_TRACK;
}

// An identity holds a whole path: filled and compared where it is, not on the
// stack.
static void keep_identity(identity_t *identity, const aka_queue_entry_t *entry)
{
    identity->cue_track = entry->cue_track;
    identity->start_ms = entry->start_ms;
    memcpy(identity->path, entry->path, sizeof(identity->path));
}

static bool same(const identity_t *identity, const aka_queue_entry_t *entry)
{
    return identity->cue_track == entry->cue_track && identity->start_ms == entry->start_ms
           && strncmp(identity->path, entry->path, sizeof(identity->path)) == 0;
}

// Writes queue.txt if what belongs in it has changed. An empty queue replaces
// the saved one only if there was a queue since boot.
static void save_queue(void)
{
    const size_t length = aka_queue_length();
    state.queue_seen = state.queue_seen || length > 0;
    if (!state.queue_seen || !aka_settings_port_card_ready()) {
        return;
    }
    state.queue_first = aka_settings_queue_window(length, aka_queue_current());
    const uint32_t hash = aka_settings_queue_hash(state.queue_first);
    if (state.queue_written && hash == state.queue_hash) {
        return;
    }
    state.queue_written = aka_settings_queue_write(aka_settings_port_queue_dir(), state.queue_first)
                          == ESP_OK;
    state.queue_hash = hash;
}

// The path, the entry and the position go to NVS together or not at all: for
// another track the path is emptied first and written last, so that a save that
// stops half way leaves no path, and never one with a position that is not its
// own. A failure is logged by the store; the next save tries again.
static esp_err_t record_position(bool another, int index, uint32_t position)
{
    esp_err_t err = another ? aka_settings_record_str("path", "") : ESP_OK;
    if (err == ESP_OK && another) {
        err = aka_settings_record_int("cue", playing.cue_track);
    }
    if (err == ESP_OK && another) {
        err = aka_settings_record_int("start_ms", (int32_t)playing.start_ms);
    }
    if (err == ESP_OK && another) {
        err = aka_settings_record_int("end_ms", (int32_t)playing.end_ms);
    }
    if (err == ESP_OK) {
        err = aka_settings_record_int("track", index);
    }
    if (err == ESP_OK) {
        err = aka_settings_record_int("pos_ms", (int32_t)position);
    }
    if (err == ESP_OK && another) {
        err = aka_settings_record_str("path", playing.path);
    }
    return err;
}

// The loaded track and the position in it. A stopped player, a source without a
// file and another session leave what was saved before.
static void save_position(void)
{
    const int current = read_playing();
    if (current == NO_TRACK || aka_session_info(&session) != ESP_OK
        || strcmp(session.source, LOCAL_SOURCE) != 0 || session.state == AKA_SESSION_STOPPED) {
        return;
    }
    const bool saved_in_queue = current >= 0 && (size_t)current >= state.queue_first
                                && (size_t)current - state.queue_first
                                       < AKA_SETTINGS_QUEUE_SAVED_MAX;
    const int index = saved_in_queue ? current - (int)state.queue_first : -1;
    const uint32_t position = session.position_ms < INT32_MAX ? session.position_ms
                                                              : (uint32_t)INT32_MAX;
    const bool another = !state.complete || index != state.saved_index
                         || !same(&state.saved, &playing);
    // The queue moves on before the player has opened the file: until a track
    // was there at two ticks, the position may still be the one before.
    if (!same(&state.saved, &playing) && !same(&state.stable, &playing)) {
        return;
    }
    keep_identity(&state.saved, &playing);
    state.saved_index = index;
    state.complete = record_position(another, index, position) == ESP_OK;
}

// State lock held.
static void save(void)
{
    if (!state.stopped) {
        save_queue();
        save_position();
    }
}

void aka_settings_state_save(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STATE);
    save();
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_STATE);
}

// A track counts as new once it was there at two ticks: the queue moves on
// before the player has opened the file and published its position.
static bool new_track(void)
{
    if (read_playing() == NO_TRACK) {
        return false;
    }
    const bool stable = same(&state.seen, &playing);
    keep_identity(&state.seen, &playing);
    if (stable) {
        keep_identity(&state.stable, &playing);
    }
    return stable && !same(&state.saved, &playing);
}

void aka_settings_state_tick(uint32_t now_ms)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STATE);
    const bool is_new = new_track();
    const aka_session_state_t current = aka_session_info(&session) == ESP_OK ? session.state
                                                                             : AKA_SESSION_STOPPED;
    const bool paused_now = current == AKA_SESSION_PAUSED && state.last_state != AKA_SESSION_PAUSED;
    state.last_state = current;
    if (is_new || paused_now || now_ms - state.saved_ms >= SAVE_EVERY_MS) {
        state.saved_ms = now_ms;
        save();
    }
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_STATE);
}

void aka_settings_state_stop(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STATE);
    state.stopped = true;
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_STATE);
}

void aka_settings_state_allow(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STATE);
    state.stopped = false;
    state.complete = false; // the reset may have taken a part
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_STATE);
}

esp_err_t aka_settings_state_erase(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STATE);
    // Without a card there is no file to reach, and nothing to report.
    const esp_err_t err = aka_settings_port_card_ready()
                              ? aka_settings_queue_remove(aka_settings_port_queue_dir())
                              : ESP_OK;
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_STATE);
    return err;
}

void aka_settings_state_reset(void)
{
    memset(&state, 0, sizeof(state));
    file_path[0] = '\0';
}
