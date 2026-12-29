// A source over a FLAC stream that was joined while it runs: the same stream
// with its frames numbered from 0, which is what the player's decoder takes.
#pragma once

#include "aka_src.h"
#include "esp_err.h"

// On success the new source owns `inner` and closes it. ESP_ERR_NO_MEM leaves
// `inner` as it was.
esp_err_t aka_mpd_flac_wrap(aka_src_t *inner, aka_src_t **out);
