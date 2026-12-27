// Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_dsd.h"
#include "aka_player_priv.h"
#include "aka_player_track.h"
#include "aka_player_trim.h"
#include "esp_log.h"

#define MS_PER_SECOND 1000
#define DOP_WORD_BITS 24

static uint64_t ms_to_frames(const aka_player_track_t *track, uint32_t ms)
{
    return (uint64_t)ms * track->info.sample_rate / MS_PER_SECOND;
}

// Goes to source frame `frame`; frames before it that the decoder cannot skip
// are dropped by the following reads.
static esp_err_t seek_frame(aka_player_track_t *track, uint64_t frame)
{
    uint64_t got = 0;
    const esp_err_t err = aka_codec_seek(track->codec, frame, &got);
    if (err == ESP_OK) {
        track->next = frame;
        track->skip = frame > got ? frame - got : 0;
    }
    return err;
}

// Puts the just-opened track on the part of its stream that `entry` plays
// (NULL: all of it), in frames of the recording: what the encoder added is not
// counted.
static esp_err_t set_up(aka_player_track_t *track, bool seekable,
                        const aka_queue_entry_t *entry, const char *hint)
{
    static uint32_t opened; // the player task's, like every track
    track->serial = ++opened;
    track->info = *aka_codec_info(track->codec);
    track->seekable = seekable;
    const aka_player_trim_t trim = aka_player_trim(&track->info, hint);
    const uint64_t start = entry != NULL ? ms_to_frames(track, entry->start_ms) : 0;
    const uint64_t stop = entry != NULL ? ms_to_frames(track, entry->end_ms) : 0;
    track->first = trim.first + start;
    track->end = trim.end;
    if (stop > 0 && (trim.end == 0 || trim.first + stop < trim.end)) {
        track->end = trim.first + stop;
    }
    if (start > 0) {
        return seek_frame(track, track->first);
    }
    // At the very start the reads drop the delay themselves: no seek needed.
    track->next = track->first;
    track->skip = track->first;
    return ESP_OK;
}

// The part after the last dot of the file name, or NULL.
static const char *extension_of(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(slash != NULL ? slash : path, '.');
    return dot != NULL ? dot + 1 : NULL;
}

esp_err_t aka_player_track_open(aka_player_track_t *track, const aka_queue_entry_t *entry)
{
    *track = (aka_player_track_t){0};
    esp_err_t err = aka_codec_open(entry->path, &track->codec);
    if (err != ESP_OK) {
        return err;
    }
    snprintf(track->path, sizeof(track->path), "%s", entry->path);
    err = set_up(track, true, entry, extension_of(entry->path));
    if (err != ESP_OK) {
        aka_player_track_close(track);
    }
    return err;
}

esp_err_t aka_player_track_open_src(aka_player_track_t *track, aka_src_t *src, const char *hint)
{
    *track = (aka_player_track_t){0};
    const bool seekable = src->seekable;
    esp_err_t err = aka_codec_open_src(src, hint, &track->codec);
    if (err == ESP_OK) {
        err = set_up(track, seekable, NULL, hint);
    }
    return err;
}

void aka_player_track_close(aka_player_track_t *track)
{
    aka_codec_close(track->codec);
    *track = (aka_player_track_t){0};
}

// From the back, so that no frame is overwritten before it is read.
static void mono_to_stereo(int32_t *frames, size_t n)
{
    for (size_t i = n; i > 0; i--) {
        const int32_t sample = frames[i - 1];
        frames[2 * i - 2] = sample;
        frames[2 * i - 1] = sample;
    }
}

// Removes what a seek left to drop from the front of the block.
static size_t drop_skipped(aka_player_track_t *track, int32_t *frames, size_t n)
{
    const size_t drop = track->skip < n ? (size_t)track->skip : n;
    track->skip -= drop;
    const size_t channels = track->info.channels;
    for (size_t i = 0; drop > 0 && i < (n - drop) * channels; i++) {
        frames[i] = frames[i + drop * channels];
    }
    return n - drop;
}

esp_err_t aka_player_track_read(aka_player_track_t *track, int32_t *frames, size_t *got,
                                bool *done)
{
    *got = 0;
    *done = false;
    size_t count = 0;
    const esp_err_t err =
        aka_codec_read(track->codec, frames, AKA_PLAYER_CHUNK_FRAMES, &count);
    const bool stream_end = err == ESP_OK && count == 0;
    count = drop_skipped(track, frames, count);
    if (track->end > 0 && track->next + count >= track->end) {
        count = track->end > track->next ? (size_t)(track->end - track->next) : 0;
        *done = true;
    }
    track->next += count;
    if (track->info.channels == 1) {
        mono_to_stereo(frames, count);
    }
    *got = count;
    *done = *done || stream_end;
    // Damage behind the end of a CUE track is the next entry's business.
    return track->end > 0 && *done ? ESP_OK : err;
}

esp_err_t aka_player_track_seek(aka_player_track_t *track, uint32_t ms)
{
    if (!track->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return seek_frame(track, track->first + ms_to_frames(track, ms));
}

uint32_t aka_player_track_duration_ms(const aka_player_track_t *track)
{
    const uint64_t end = track->end > 0 ? track->end : track->info.total_frames;
    if (track->info.sample_rate == 0 || end <= track->first) {
        return 0;
    }
    const uint64_t ms = (end - track->first) * MS_PER_SECOND / track->info.sample_rate;
    return ms < UINT32_MAX ? (uint32_t)ms : UINT32_MAX;
}

bool aka_player_is_dsd(const aka_codec_info_t *info)
{
    return info->bit_depth == AKA_DSD_SOURCE_BITS;
}

int aka_player_output_bits(const aka_codec_info_t *info)
{
    if (aka_player_is_dsd(info)) {
        return DOP_WORD_BITS;
    }
    if (info->bit_depth <= 16) {
        return 16;
    }
    return info->bit_depth <= 24 ? 24 : 32;
}

// The output that is open, or was last asked for, carries DoP frames of a DSD
// track. Those go through aka_dsd, which mutes around every start and stop and
// switches the DAC. Used by the player task only.
static bool dop_output;

static esp_err_t open_checked(esp_err_t err, uint32_t rate)
{
    if (err == ESP_ERR_INVALID_ARG) {
        ESP_LOGE(AKA_PLAYER_TAG, "unsupported rate=%" PRIu32, rate);
        return ESP_ERR_NOT_SUPPORTED;
    }
    return err;
}

esp_err_t aka_player_output_open(const aka_codec_info_t *info)
{
    // The player holds no stream here: an open one is `dsd`'s or `tone`'s.
    if (aka_audio_is_open()) {
        ESP_LOGE(AKA_PLAYER_TAG, "audio is busy");
        return ESP_ERR_NOT_ALLOWED;
    }
    dop_output = aka_player_is_dsd(info);
    if (dop_output) {
        return open_checked(aka_dsd_output_prepare(info->sample_rate), info->sample_rate);
    }
    // PCM into a DAC that could not be taken out of DoP would be noise.
    const esp_err_t released = aka_dsd_output_release();
    if (released != ESP_OK) {
        ESP_LOGE(AKA_PLAYER_TAG, "dac still in dop");
        return released;
    }
    return open_checked(aka_audio_open((int)info->sample_rate, aka_player_output_bits(info),
                                       AKA_AUDIO_CHANNELS, 0),
                        info->sample_rate);
}

esp_err_t aka_player_output_write(const int32_t *frames, size_t n)
{
    return dop_output ? aka_dsd_output_write(frames, n, 0) : aka_audio_write(frames, n, 0);
}

esp_err_t aka_player_output_pause(bool pause)
{
    return dop_output ? aka_dsd_output_pause(pause) : aka_audio_pause(pause);
}

esp_err_t aka_player_output_flush(void)
{
    return dop_output ? aka_dsd_output_flush() : aka_audio_flush();
}

esp_err_t aka_player_output_close(void)
{
    return dop_output ? aka_dsd_output_finish() : aka_audio_close();
}
