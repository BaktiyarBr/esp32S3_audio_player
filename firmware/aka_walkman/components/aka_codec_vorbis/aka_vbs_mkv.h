// What the headers of a Matroska file say about the track that is played.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "aka_vbs_codec.h"
#include "aka_vbs_ebml.h"
#include "esp_err.h"

#define AKA_VBS_MKV_EBML 0x1a45dfa3u
#define AKA_VBS_MKV_SEGMENT 0x18538067u
#define AKA_VBS_MKV_CLUSTER 0x1f43b675u
#define AKA_VBS_MKV_STRIP_MAX 64

typedef struct {
    uint64_t segment_end;   // or AKA_VBS_EBML_UNKNOWN
    uint64_t first_cluster; // where it starts
    uint64_t first_cluster_end;
    uint64_t scale_ns;      // of a tick of the timestamps
    double duration;        // in ticks; 0 if not given
    uint64_t track;         // number of the track; 0: none chosen
    aka_vbs_format_t format;
    uint8_t *setup; // CodecPrivate
    size_t setup_len;
    uint8_t strip[AKA_VBS_MKV_STRIP_MAX]; // cut from the front of every frame
    size_t strip_len;
} aka_vbs_mkv_head_t;

// Reads from the start of the file up to the first cluster, and leaves the
// source at it, or inside it if the source cannot go back. ESP_ERR_NOT_SUPPORTED without an audio track that can be
// decoded. head->setup is the caller's to free, whatever is returned.
esp_err_t aka_vbs_mkv_read_head(aka_src_t *src, aka_vbs_mkv_head_t *head);

// The setup of the codec; it points into head->setup.
esp_err_t aka_vbs_mkv_setup(const aka_vbs_mkv_head_t *head, aka_vbs_setup_t *setup);
