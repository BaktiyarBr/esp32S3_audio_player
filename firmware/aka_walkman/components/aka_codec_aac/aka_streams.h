// The two containers: MP4 and raw ADTS. Both take a source at its first byte.
// Plain C, tested on the host.
#pragma once

#include <stdbool.h>

#include "aka_aac_priv.h"
#include "aka_mp4.h"

// `head` is the AKA_HEAD_BYTES already read from the source, its first bytes.

// Finds and loads the "moov" box and picks the audio track; `track` points into
// memory that the packets own. A source that cannot seek needs the moov box
// before the media data.
esp_err_t aka_aac_mp4_packets_open(aka_src_t *src, const uint8_t *head, aka_packets_t **out,
                                   aka_mp4_track_t *track);

// ADTS frames, headers included.
esp_err_t aka_adts_packets_open(aka_src_t *src, const uint8_t *head, aka_packets_t **out);

// Whether `head` starts with an ADTS frame header.
bool aka_adts_probe(const uint8_t *head, size_t len);
