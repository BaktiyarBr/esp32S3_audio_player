// What is saved of the playback: the queue (queue.txt), the track and where in
// it. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_session.h"
#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "esp_log.h"

#define TAG AKA_SETTINGS_TAG
#define SAVE_EVERY_MS 10000
#define LOCAL_SOURCE "local"

AKA_SETTING(path, STRING, "", 0, AKA_SETTING_STRING_MAX, 0); // of the track
AKA_SETTING(track, INT, -1, -1, AKA_SETTINGS_QUEUE_SAVED_MAX - 1, 0); // in queue.txt
AKA_SETTING(pos_ms, INT, 0, 0, INT32_MAX, 0);
AKA_SETTING(cue, INT, 0, 0, UINT16_MAX, 0); // of a CUE entry: number, start, end
AKA_SETTING(start_ms, INT, 0, 0, INT32_MAX, 0);
AKA_SETTING(end_ms, INT, 0, 0, INT32_MAX, 0);

// The track that was started last. Behind the PLAYING lock.
static struct {
    aka_queue_entry_t entry;
    unsigned serial; // counts the tracks that were started
    bool from_file;
} started;

// Behind the STATE lock.
static struct {
    unsigned serial;     // of the track that was saved last
    bool was_playing;    // at the last tick
    bool queue_seen;     // the queue had entries since boot
    bool queue_written;  // and `queue_hash` is what the file holds
    uint32_t queue_hash;
    size_t queue_first;  // of the part that is saved
    uint32_t saved_ms;
    bool stopped;        // after a factory reset
} state;

static aka_queue_entry_t playing;  // scratch of save_position(), not on the stack
static aka_queue_entry_t queued;   // likewise, of matches()
static aka_session_info_t session; // likewise

void aka_settings_track_started(const aka_queue_entry_t *entry, bool from_file)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_PLAYING);
    started.entry = *entry;
    started.from_file = from_file;
    started.serial++;
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_PLAYING);
}

static unsigned read_started(aka_queue_entry_t *entry, bool *from_file)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_PLAYING);
    *entry = started.entry;
    *from_file = started.from_file;
    const unsigned serial = started.serial;
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_PLAYING);
    return serial;
}

// Whether the queue's entry `index` is this track.
static bool matches(int index, const char *path, int32_t cue, int32_t start_ms)
{
    return index >= 0 && aka_queue_get((size_t)index, &queued) == ESP_OK
           && strcmp(queued.path, path) == 0 && queued.cue_track == cue
           && queued.start_ms == (uint32_t)start_ms;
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
    state.queue_written =
        aka_settings_queue_write(aka_settings_port_queue_dir(), state.queue_first) == ESP_OK;
    state.queue_hash = hash;
}

// The loaded track and the position in it. A stopped player, a source without a
// file and another session leave what was saved before.
static void save_position(void)
{
    bool from_file = false;
    state.serial = read_started(&playing, &from_file);
    if (state.serial == 0 || !from_file || aka_session_info(&session) != ESP_OK
        || strcmp(session.source, LOCAL_SOURCE) != 0 || session.state == AKA_SESSION_STOPPED) {
        return;
    }
    const int current = aka_queue_current();
    int index = -1;
    if (matches(current, playing.path, playing.cue_track, (int32_t)playing.start_ms)
        && (size_t)current >= state.queue_first
        && (size_t)current - state.queue_first < AKA_SETTINGS_QUEUE_SAVED_MAX) {
        index = current - (int)state.queue_first;
    }
    const uint32_t position =
        session.position_ms < INT32_MAX ? session.position_ms : (uint32_t)INT32_MAX;
    // A failure is logged by the store; the next save tries again.
    (void)aka_settings_record_str("path", playing.path);
    (void)aka_settings_record_int("cue", playing.cue_track);
    (void)aka_settings_record_int("start_ms", (int32_t)playing.start_ms);
    (void)aka_settings_record_int("end_ms", (int32_t)playing.end_ms);
    (void)aka_settings_record_int("track", index);
    (void)aka_settings_record_int("pos_ms", (int32_t)position);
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

void aka_settings_state_tick(uint32_t now_ms)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STATE);
    bool from_file = false;
    const bool new_track = read_started(&playing, &from_file) != state.serial;
    const bool known = aka_session_info(&session) == ESP_OK;
    const bool is_playing = known && session.state == AKA_SESSION_PLAYING;
    const bool paused_now =
        known && state.was_playing && session.state == AKA_SESSION_PAUSED;
    state.was_playing = is_playing;
    if (new_track || paused_now || now_ms - state.saved_ms >= SAVE_EVERY_MS) {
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
    memset(&started, 0, sizeof(started));
}
