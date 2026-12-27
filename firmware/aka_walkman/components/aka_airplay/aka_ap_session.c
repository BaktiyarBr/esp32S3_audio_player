// See aka_ap_session.h.
#include <stdio.h>
#include <string.h>

#include "aka_ap_glue.h"
#include "aka_ap_session.h"
#include "aka_dsp.h"
#include "aka_image.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define TAG "airplay"
#define SOURCE "AirPlay"
#define MS_PER_S 1000u
// A cover this young when the title changes is the new track's.
#define COVER_FRESH_MS 3000u

static aka_session_t *session;
static aka_session_info_t info;
static uint32_t position_at_ms; // when info.position_ms was right
static uint32_t cover_at_ms;
static uint32_t published_position; // as computed for the last publish

// ---------------- the player's keys ----------------

static esp_err_t post(aka_ap_msg_type_t type, int value)
{
    const aka_ap_msg_t msg = {.type = type, .value = value};
    aka_ap_ctrl_post(&msg);
    return ESP_OK;
}

static esp_err_t on_play_pause(void *ctx)
{
    (void)ctx;
    return post(AKA_AP_MSG_PLAY_PAUSE, 0);
}

static esp_err_t on_next(void *ctx)
{
    (void)ctx;
    return post(AKA_AP_MSG_NEXT, 0);
}

static esp_err_t on_prev(void *ctx)
{
    (void)ctx;
    return post(AKA_AP_MSG_PREV, 0);
}

// The user's own change takes effect at once; the sender is told afterwards.
static esp_err_t on_set_volume(void *ctx, int percent)
{
    (void)ctx;
    const esp_err_t err = aka_dsp_set_volume(percent);
    // What was set may be less: the low-battery limit.
    return err == ESP_OK ? post(AKA_AP_MSG_USER_VOLUME, aka_dsp_volume()) : err;
}

// ---------------- what is shown ----------------

static uint32_t position_now(uint32_t now_ms)
{
    uint32_t position = info.position_ms;
    if (info.state == AKA_SESSION_PLAYING) {
        position += now_ms - position_at_ms;
    }
    return info.duration_ms > 0 && position > info.duration_ms ? info.duration_ms : position;
}

static void publish(uint32_t now_ms)
{
    if (session == NULL) {
        return;
    }
    static aka_session_info_t out; // too large for the stack
    out = info;
    out.position_ms = position_now(now_ms);
    published_position = out.position_ms;
    const esp_err_t err = aka_session_publish(session, &out);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "publish rc=%s", esp_err_to_name(err));
    }
}

static void clear_info(void)
{
    info = (aka_session_info_t){.state = AKA_SESSION_STOPPED};
    strcpy(info.format, SOURCE);
}

esp_err_t aka_ap_session_register(void)
{
    const aka_session_ops_t ops = {.play_pause = on_play_pause, .next = on_next,
                                   .prev = on_prev, .set_volume = on_set_volume};
    clear_info();
    return aka_session_register(SOURCE, &ops, &session);
}

void aka_ap_session_unregister(void)
{
    aka_session_unregister(session);
    session = NULL;
}

static void activate(aka_session_t *which)
{
    const esp_err_t err = aka_session_activate(which);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "activate rc=%s", esp_err_to_name(err));
    }
}

static void set_state(aka_session_state_t state, uint32_t now_ms)
{
    info.position_ms = position_now(now_ms);
    position_at_ms = now_ms;
    info.state = state;
    publish(now_ms);
}

void aka_ap_session_state(aka_session_state_t state, bool show, uint32_t now_ms)
{
    set_state(state, now_ms);
    if (show && session != NULL) {
        activate(session);
    }
}

void aka_ap_session_end(void)
{
    clear_info();
    publish(0);
    activate(NULL);
}

void aka_ap_session_yield(uint32_t now_ms)
{
    if (info.state == AKA_SESSION_PLAYING) {
        set_state(AKA_SESSION_PAUSED, now_ms);
    }
    activate(NULL);
}

static void copy_text(char *to, const char *from)
{
    // Both ends are NUL-terminated; upstream's texts are the shorter ones.
    snprintf(to, AKA_SESSION_TEXT_MAX, "%s", from);
}

void aka_ap_session_metadata(const playback_metadata_t *meta, uint32_t now_ms)
{
    const bool text = meta->title[0] != '\0' || meta->artist[0] != '\0' || meta->album[0] != '\0';
    if (text) {
        if (strncmp(info.title, meta->title, METADATA_STRING_MAX - 1) != 0) {
            info.position_ms = 0;
            info.duration_ms = 0;
            position_at_ms = now_ms;
            info.has_cover = info.has_cover && now_ms - cover_at_ms < COVER_FRESH_MS;
        }
        copy_text(info.title, meta->title);
        copy_text(info.artist, meta->artist);
        copy_text(info.album, meta->album);
    }
    if (meta->duration_secs > 0 || meta->position_secs > 0) {
        info.duration_ms = meta->duration_secs * MS_PER_S;
        info.position_ms = meta->position_secs * MS_PER_S;
        position_at_ms = now_ms;
    }
    publish(now_ms);
}

void aka_ap_session_cover(const uint8_t *bits, uint32_t now_ms)
{
    memcpy(info.cover, bits, sizeof(info.cover));
    info.has_cover = true;
    cover_at_ms = now_ms;
    publish(now_ms);
}

void aka_ap_session_tick(uint32_t now_ms)
{
    if (info.state == AKA_SESSION_PLAYING && position_now(now_ms) != published_position) {
        publish(now_ms);
    }
}

// ---------------- cover art (runs on the RTSP task) ----------------

typedef struct {
    aka_stream_t base;
    const uint8_t *data;
    size_t left;
} memory_stream_t;

static size_t memory_read(aka_stream_t *stream, void *buffer, size_t len)
{
    memory_stream_t *memory = (memory_stream_t *)stream;
    const size_t got = len < memory->left ? len : memory->left;
    if (buffer != NULL) {
        memcpy(buffer, memory->data, got);
    }
    memory->data += got;
    memory->left -= got;
    return got;
}

void aka_airplay_artwork(const uint8_t *data, size_t len)
{
    if (data == NULL || len < 2) {
        return;
    }
    const bool jpeg = data[0] == 0xff && data[1] == 0xd8;
    const bool png = data[0] == 0x89 && data[1] == 'P';
    aka_thumb_t *thumb = heap_caps_malloc(sizeof(*thumb), MALLOC_CAP_SPIRAM);
    if (thumb == NULL || !(jpeg || png)) {
        heap_caps_free(thumb);
        return;
    }
    memory_stream_t memory = {.base = {.read = memory_read}, .data = data, .left = len};
    const aka_image_result_t result = jpeg ? aka_jpeg_decode(&memory.base, thumb)
                                           : aka_png_decode(&memory.base, thumb);
    if (result == AKA_IMAGE_OK) {
        aka_ap_msg_t msg = {.type = AKA_AP_MSG_COVER};
        aka_thumb_finish(thumb, msg.cover);
        aka_ap_ctrl_post(&msg);
        ESP_LOGI(TAG, "cover bytes=%u", (unsigned)len);
    } else {
        ESP_LOGW(TAG, "cover not decoded");
    }
    heap_caps_free(thumb);
}
