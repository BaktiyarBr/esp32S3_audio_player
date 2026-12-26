// What the screens do with tracks: play them and put them into the queue.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "browse_data.h"

// Replaces the queue with the track in row `index` of the list and the tracks
// behind it, and plays. ESP_ERR_NOT_FOUND: no such file; the queue is as it
// was. ESP_ERR_INVALID_SIZE, ESP_ERR_NO_MEM, errors of aka_player_play_queue().
esp_err_t aka_browse_play_list(const aka_browse_query_t *query, size_t index);

// Into the queue, behind the current entry or at the end.
esp_err_t aka_browse_queue_track(const char *path, bool next);

// Plays the whole album of the track, from its first. ESP_ERR_NOT_FOUND: the
// library has no album with it.
esp_err_t aka_browse_play_album(const aka_library_item_t *track);
