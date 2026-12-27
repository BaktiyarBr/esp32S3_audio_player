// Brings back the queue, the track and the position at boot, paused. The player
// cannot open a track paused, so its output is replaced by one that throws the
// frames away until it is paused: nothing reaches the DAC. Plain C, tested on
// the host.
#include <inttypes.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_audio.h"
#include "aka_player.h"
#include "aka_player_priv.h" // the queue's cursor: there is no "play entry n"
#include "aka_session.h"
#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "esp_log.h"

#define TAG AKA_SETTINGS_TAG

static char path[AKA_SETTING_TEXT_MAX];
static aka_queue_entry_t entry;
static aka_session_info_t session;

static bool is_saved_entry(int index)
{
    return index >= 0 && aka_queue_get((size_t)index, &entry) == ESP_OK
           && strcmp(entry.path, path) == 0
           && entry.cue_track == aka_settings_int("cue", 0)
           && entry.start_ms == (uint32_t)aka_settings_int("start_ms", 0);
}

// Starts the queue's entry `index`. The player moves on by itself from a track
// that does not open, so what is current afterwards is checked.
static esp_err_t start_from_queue(int index)
{
    esp_err_t err;
    if (index == 0) {
        err = aka_player_play_queue();
    } else {
        bool moved = aka_player_queue_first(&entry);
        for (int i = 1; moved && i < index; i++) {
            moved = aka_player_queue_next(false, &entry);
        }
        err = moved ? aka_player_next() : ESP_ERR_NOT_FOUND;
    }
    return err == ESP_OK && aka_queue_current() != index ? ESP_FAIL : err;
}

static esp_err_t seek_saved(uint32_t position)
{
    if (position == 0 || aka_session_info(&session) != ESP_OK
        || (session.duration_ms > 0 && position >= session.duration_ms)) {
        return ESP_OK; // from the start
    }
    const esp_err_t err = aka_player_seek(position);
    return err == ESP_ERR_NOT_SUPPORTED ? ESP_OK : err;
}

// Loads the track, paused at `position`.
static esp_err_t load(bool from_queue, int index, uint32_t position)
{
    esp_err_t err = aka_audio_set_sink(aka_settings_port_silent_sink());
    if (err != ESP_OK) {
        return err;
    }
    err = from_queue ? start_from_queue(index) : aka_player_play(path);
    if (err == ESP_OK) {
        err = aka_player_pause();
    }
    if (err == ESP_OK) {
        err = seek_saved(position);
    }
    if (err != ESP_OK) {
        (void)aka_player_stop(); // never left playing
    }
    const esp_err_t restored = aka_audio_set_sink(NULL);
    if (restored != ESP_OK) {
        ESP_LOGE(TAG, "output rc=%s", esp_err_to_name(restored));
    }
    return err;
}

static void skipped(esp_err_t why)
{
    ESP_LOGI(TAG, "resume skipped");
    ESP_LOGD(TAG, "resume rc=%s", esp_err_to_name(why));
}

static bool is_file(const char *name)
{
    struct stat info;
    return stat(name, &info) == 0 && S_ISREG(info.st_mode);
}

static void restore_queue(void)
{
    if (aka_queue_length() > 0) {
        return;
    }
    const esp_err_t err = aka_settings_queue_read(aka_settings_port_queue_dir());
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "queue read rc=%s", esp_err_to_name(err));
    }
}

// The saved queue and, with `track`, the saved track in it, loaded and paused.
static esp_err_t restore(bool track)
{
    const bool shuffle = aka_queue_shuffle();
    aka_queue_set_shuffle(false, 0); // the queue in its own order, to find the entry
    restore_queue();
    esp_err_t err = ESP_OK;
    if (track) {
        const int index = (int)aka_settings_int("track", -1);
        const bool from_queue = is_saved_entry(index);
        err = load(from_queue, index, (uint32_t)aka_settings_int("pos_ms", 0));
    }
    if (shuffle) {
        aka_queue_set_shuffle(true, aka_settings_port_random()); // the current one first
    }
    return err;
}

void aka_settings_resume(void)
{
    if (!aka_settings_int("resume", 1)
        || aka_settings_get_str("path", path, sizeof(path)) != ESP_OK) {
        return;
    }
    // No path: nothing was saved, or a save stopped half way. A saved queue
    // still comes back.
    if (path[0] == '\0') {
        if (aka_settings_port_card_ready()) {
            (void)restore(false);
        }
        return;
    }
    if (!aka_settings_port_card_ready() || !is_file(path)) {
        skipped(ESP_ERR_NOT_FOUND);
        return;
    }
    const esp_err_t err = restore(true);
    if (err != ESP_OK || aka_session_info(&session) != ESP_OK) {
        skipped(err);
        return;
    }
    ESP_LOGI(TAG, "resume file=%s pos_ms=%" PRIu32, path, session.position_ms);
    ESP_LOGI(TAG, "resume state=%s",
             session.state == AKA_SESSION_PAUSED ? "paused" : "not paused");
}
