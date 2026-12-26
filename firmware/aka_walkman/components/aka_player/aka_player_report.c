// Plain C, tested on the host.
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_player_port.h"
#include "aka_player_report.h"
#include "esp_log.h"

#define HZ_PER_KHZ 1000

static const char *event_name(aka_event_id_t id)
{
    switch (id) {
    case AKA_EVENT_PLAY_STARTED: return "started";
    case AKA_EVENT_PLAY_PAUSED: return "paused";
    case AKA_EVENT_PLAY_STOPPED: return "stopped";
    case AKA_EVENT_PLAY_TRACK_CHANGED: return "track changed";
    default: return "error";
    }
}

void aka_player_report_event(aka_event_id_t id, int queue_index, esp_err_t err,
                             const char *note)
{
    const aka_event_play_t payload = {.queue_index = queue_index, .err = err};
    ESP_LOGI(AKA_PLAYER_TAG, "event %s%s", event_name(id), note);
    aka_player_port_post(id, &payload, sizeof(payload));
}

// "FLAC 24/96": the extension, the bit depth and the rate in kHz.
static void format_text(char *out, size_t size, const char *extension,
                        const aka_codec_info_t *codec)
{
    char name[8] = "";
    for (size_t i = 0; extension != NULL && extension[i] != '\0' && i < sizeof(name) - 1; i++) {
        name[i] = (char)toupper((unsigned char)extension[i]);
    }
    const uint32_t khz = codec->sample_rate / HZ_PER_KHZ;
    const uint32_t tenths = codec->sample_rate % HZ_PER_KHZ / 100;
    char rate[16];
    if (tenths != 0) {
        snprintf(rate, sizeof(rate), "%" PRIu32 ".%" PRIu32, khz, tenths);
    } else {
        snprintf(rate, sizeof(rate), "%" PRIu32, khz);
    }
    snprintf(out, size, "%s%s%u/%s", name, name[0] != '\0' ? " " : "",
             (unsigned)codec->bit_depth, rate);
}

void aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                const aka_session_info_t *given, const char *hint,
                                const aka_codec_info_t *codec)
{
    if (given != NULL) {
        *info = *given;
        if (info->format[0] == '\0') {
            const bool is_extension = hint != NULL && strchr(hint, '/') == NULL;
            format_text(info->format, sizeof(info->format), is_extension ? hint : NULL, codec);
        }
    } else {
        *info = (aka_session_info_t){0};
        const char *slash = strrchr(entry->path, '/');
        const char *name = slash != NULL ? slash + 1 : entry->path;
        const char *dot = strrchr(name, '.');
        const int stem = dot != NULL && dot != name ? (int)(dot - name) : (int)strlen(name);
        if (entry->cue_track > 0) {
            snprintf(info->title, sizeof(info->title), "%.*s #%u", stem, name,
                     (unsigned)entry->cue_track);
        } else {
            snprintf(info->title, sizeof(info->title), "%.*s", stem, name);
        }
        format_text(info->format, sizeof(info->format), dot != NULL ? dot + 1 : NULL, codec);
    }
    if (info->source[0] == '\0') {
        snprintf(info->source, sizeof(info->source), "%s", AKA_PLAYER_LOCAL_SOURCE);
    }
}
