// Everything a frame shows, taken from the active session and the rest of the
// player. Reads no card. Plain C, tested on the host.
#include <string.h>

#include "aka_dsp.h"
#include "aka_np_priv.h"
#include "aka_power.h"
#include "aka_ui.h"

#define LOCAL_SOURCE "local" // the session of the local player
#define MS_PER_S 1000u
#define FNV_OFFSET 2166136261u
#define FNV_PRIME 16777619u

static const char *first_of(const char *preferred, const char *otherwise)
{
    return preferred[0] != '\0' ? preferred : otherwise;
}

void aka_np_view_gather(aka_np_view_t *view)
{
    if (aka_session_info(&view->session) != ESP_OK) {
        view->session = (aka_session_info_t){0};
    }
    const bool local = strcmp(view->session.source, LOCAL_SOURCE) == 0;
    const bool known = local && aka_np_media_get(&view->media);
    if (!known) {
        view->media = (aka_np_media_t){0};
    }
    view->title = first_of(view->media.title, view->session.title);
    view->artist = first_of(view->media.artist, view->session.artist);
    view->album = first_of(view->media.album, view->session.album);
    view->cover = view->media.has_cover     ? view->media.cover
                  : view->session.has_cover ? view->session.cover
                                            : NULL;
    aka_np_badge(view->badge, sizeof(view->badge), view->session.format, view->media.kind);
    view->volume = aka_dsp_volume();
    const aka_power_status_t power = aka_power_status();
    view->battery_percent = power.soc_percent;
    view->queue_length = aka_queue_length();
    view->locked = aka_ui_locked();
    view->bluetooth = aka_np_port_bluetooth_on();
}

static uint32_t mix(uint32_t hash, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ bytes[i]) * FNV_PRIME;
    }
    return hash;
}

// With the terminator, so that two texts cannot run into one.
static uint32_t mix_text(uint32_t hash, const char *text)
{
    return mix(hash, text, strlen(text) + 1);
}

uint32_t aka_np_view_signature(const aka_np_view_t *view)
{
    const uint32_t numbers[] = {
        (uint32_t)view->session.state,
        view->session.position_ms / MS_PER_S,
        view->session.duration_ms / MS_PER_S,
        (uint32_t)view->volume,
        (uint32_t)view->battery_percent,
        (uint32_t)view->queue_length,
        view->locked ? 1u : 0u,
        view->bluetooth ? 1u : 0u,
    };
    uint32_t hash = mix(FNV_OFFSET, numbers, sizeof(numbers));
    hash = mix_text(hash, view->title);
    hash = mix_text(hash, view->artist);
    hash = mix_text(hash, view->album);
    hash = mix_text(hash, view->badge);
    if (view->cover != NULL) {
        hash = mix(hash, view->cover, AKA_SESSION_COVER_BYTES);
    }
    return hash;
}
