// Plain C, tested on the host.
#include <string.h>

#include "aka_player_ahead.h"
#include "aka_player_priv.h"
#include "esp_log.h"

bool aka_player_same_entry(const aka_queue_entry_t *a, const aka_queue_entry_t *b)
{
    return a->cue_track == b->cue_track && a->start_ms == b->start_ms && a->end_ms == b->end_ms
           && strcmp(a->path, b->path) == 0;
}

void aka_player_ahead_drop(aka_player_ahead_t *ahead)
{
    if (ahead->state != AKA_PLAYER_AHEAD_NONE && ahead->state != AKA_PLAYER_AHEAD_FAILED) {
        aka_player_track_close(ahead->track);
    }
    ahead->state = AKA_PLAYER_AHEAD_NONE;
    ahead->damage = ESP_OK;
}

void aka_player_ahead_update(aka_player_ahead_t *ahead, aka_player_track_t *spare)
{
    aka_queue_entry_t next;
    if (!aka_player_queue_peek(true, &next)) {
        aka_player_ahead_drop(ahead);
        return;
    }
    if (ahead->state != AKA_PLAYER_AHEAD_NONE && aka_player_same_entry(&next, &ahead->entry)) {
        return;
    }
    aka_player_ahead_drop(ahead);
    ahead->entry = next;
    ahead->track = spare;
    const esp_err_t err = aka_player_track_open(spare, &ahead->entry);
    if (err != ESP_OK) {
        // It is tried again, and reported, when its turn comes.
        char name[AKA_QUEUE_PATH_MAX + 8];
        aka_queue_label(&next, name, sizeof(name));
        ESP_LOGW(AKA_PLAYER_TAG, "next not ready file=%s rc=%s", name, esp_err_to_name(err));
    }
    ahead->state = err == ESP_OK ? AKA_PLAYER_AHEAD_READY : AKA_PLAYER_AHEAD_FAILED;
}

bool aka_player_ahead_fits(const aka_player_ahead_t *ahead, const aka_codec_info_t *current)
{
    if (ahead->state != AKA_PLAYER_AHEAD_READY) {
        return false;
    }
    const aka_codec_info_t *next = &ahead->track->info;
    // DSD never joins: nothing may follow it into a stream that is in DoP mode.
    return !aka_player_is_dsd(current) && !aka_player_is_dsd(next)
           && next->sample_rate == current->sample_rate
           && aka_player_output_bits(next) == aka_player_output_bits(current);
}
