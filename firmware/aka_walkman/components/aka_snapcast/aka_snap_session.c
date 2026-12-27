#include <stdio.h>
#include <string.h>

#include "aka_snap_json.h"
#include "aka_snap_session.h"
#include "esp_log.h"

#define TAG AKA_SNAP_TAG
#define US_PER_S 1000000
#define US_PER_MS 1000
#define QUICK_SYNCS 24
#define QUICK_SYNC_US (20 * US_PER_MS)
#define SYNC_US US_PER_S
#define VOLUME_TICK_US (100 * US_PER_MS) // one step of a rising volume
#define STATS_US (60LL * US_PER_S)
#define RETRY_US (2LL * US_PER_S)
// A chunk is heard bufferMs after its stamp, so it is never due much later than
// that from now. One that claims to be is not waited for.
#define AHEAD_MAX_US (2LL * US_PER_S)
#define MESSAGE_BYTES 512

static int64_t now_us(const aka_snap_session_t *session)
{
    return session->out.now_us(session->out.ctx);
}

bool aka_snap_session_audible(const aka_snap_session_t *session)
{
    return aka_snap_play_sounding(&session->play) && !session->local_mute
           && !session->settings.muted;
}

bool aka_snap_session_holds_output(const aka_snap_session_t *session)
{
    return session->play.open;
}

// ---------------- what the screen shows ----------------

static bool supported_rate(uint32_t rate)
{
    return rate == 44100 || rate == 48000 || rate == 88200 || rate == 96000 || rate == 176400
           || rate == 192000;
}

static void describe(const aka_snap_session_t *session, aka_snap_status_t *status)
{
    memset(status, 0, sizeof(*status));
    const bool muted = session->local_mute || session->settings.muted;
    status->state = session->decoder == NULL ? AKA_SESSION_STOPPED
                    : muted                  ? AKA_SESSION_PAUSED
                    : session->play.open     ? AKA_SESSION_PLAYING
                                             : AKA_SESSION_STOPPED;
    snprintf(status->name, sizeof(status->name), "%s", session->name);
    if (session->decoder == NULL) {
        return;
    }
    char codec[5] = {0};
    for (size_t i = 0; i < sizeof(codec) - 1 && session->codec[i] != '\0'; i++) {
        const char c = session->codec[i];
        codec[i] = c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
    }
    snprintf(status->format, sizeof(status->format), "%s %u/%u", codec,
             (unsigned)(session->format.rate / 1000), (unsigned)session->format.bits);
}

static const char *state_name(aka_session_state_t state)
{
    return state == AKA_SESSION_PLAYING  ? "playing"
           : state == AKA_SESSION_PAUSED ? "muted"
                                         : "stopped";
}

static void refresh(aka_snap_session_t *session)
{
    aka_snap_status_t status;
    describe(session, &status);
    if (memcmp(&status, &session->status, sizeof(status)) == 0) {
        return;
    }
    if (status.state != session->status.state) {
        ESP_LOGI(TAG, "state=%s", state_name(status.state));
    }
    session->status = status;
    session->host.changed(session->host.ctx);
}

const aka_snap_status_t *aka_snap_session_status(const aka_snap_session_t *session)
{
    return &session->status;
}

// ---------------- sending ----------------

static esp_err_t send_message(aka_snap_session_t *session, const uint8_t *data, size_t len)
{
    return len == 0 ? ESP_ERR_INVALID_SIZE : session->host.send(session->host.ctx, data, len);
}

static void send_time(aka_snap_session_t *session)
{
    uint8_t message[AKA_SNAP_HEADER_BYTES + 8];
    const size_t len = aka_snap_build_time(message, sizeof(message), ++session->time_id,
                                           now_us(session));
    if (send_message(session, message, len) != ESP_OK) {
        ESP_LOGD(TAG, "time request not sent");
    }
}

static void send_report(aka_snap_session_t *session)
{
    int volume = 0;
    if (!session->have_settings || !aka_snap_volume_report(&session->volume, &volume)) {
        return;
    }
    uint8_t message[MESSAGE_BYTES];
    const size_t len = aka_snap_build_client_info(message, sizeof(message), volume,
                                                  session->settings.muted, now_us(session));
    if (send_message(session, message, len) != ESP_OK) {
        ESP_LOGW(TAG, "volume not reported");
        return;
    }
    ESP_LOGI(TAG, "reported volume=%d", volume);
}

// ---------------- the volume ----------------

static void volume_tick(aka_snap_session_t *session, bool audible)
{
    const int player = session->host.volume(session->host.ctx);
    const int wanted = aka_snap_volume_tick(&session->volume, player, audible);
    if (wanted < 0) {
        return;
    }
    session->host.set_volume(session->host.ctx, wanted);
    aka_snap_volume_set(&session->volume, wanted, session->host.volume(session->host.ctx));
    if (session->volume.target < 0) {
        ESP_LOGI(TAG, "volume=%d", session->volume.player);
    }
}

// A quieter volume of the server is in place before the first frame is heard.
static void lower_volume_first(aka_snap_session_t *session)
{
    const int target = session->volume.target;
    // Not while somebody else is on the output: that volume is theirs.
    const bool ours = session->play.open || !session->out.busy(session->out.ctx);
    if (ours && target >= 0 && target < session->host.volume(session->host.ctx)) {
        volume_tick(session, true);
    }
}

int aka_snap_session_leave_volume(const aka_snap_session_t *session)
{
    return aka_snap_volume_leave(&session->volume, session->host.volume(session->host.ctx));
}

// ---------------- the connection ----------------

void aka_snap_session_init(aka_snap_session_t *session, const aka_snap_out_t *out,
                           const aka_snap_host_t *host)
{
    memset(session, 0, sizeof(*session));
    session->host = *host;
    session->out = *out;
    aka_snap_play_init(&session->play, out);
    aka_snap_volume_init(&session->volume, host->volume(host->ctx));
    session->stats_due_us = now_us(session) + STATS_US;
}

static void end_stream(aka_snap_session_t *session)
{
    aka_snap_play_stop(&session->play);
    aka_snap_decoder_close(session->decoder);
    session->decoder = NULL;
    session->codec[0] = '\0';
}

esp_err_t aka_snap_session_connected(aka_snap_session_t *session, const char *mac,
                                     const char *version)
{
    end_stream(session);
    aka_snap_clock_reset(&session->clock);
    aka_snap_volume_connected(&session->volume);
    session->have_settings = false;
    session->settings = (aka_snap_settings_t){0};
    session->name[0] = '\0';
    session->quick_syncs = QUICK_SYNCS;
    session->time_due_us = now_us(session);
    session->tick_due_us = session->time_due_us;
    session->retry_us = 0;
    session->out_failed = false;
    uint8_t message[MESSAGE_BYTES];
    const size_t len = aka_snap_build_hello(message, sizeof(message), mac, version,
                                            session->time_due_us);
    refresh(session);
    return send_message(session, message, len);
}

void aka_snap_session_disconnected(aka_snap_session_t *session)
{
    end_stream(session);
    session->have_settings = false;
    refresh(session);
}

void aka_snap_session_toggle(aka_snap_session_t *session)
{
    session->local_mute = !session->local_mute;
    ESP_LOGI(TAG, "muted on the player=%d", session->local_mute);
    if (session->local_mute) {
        aka_snap_play_stop(&session->play);
    }
    session->busy = false;
    refresh(session);
}

void aka_snap_session_name(aka_snap_session_t *session, const char *name)
{
    snprintf(session->name, sizeof(session->name), "%s", name);
    refresh(session);
}

// ---------------- the messages ----------------

static esp_err_t on_settings(aka_snap_session_t *session, const uint8_t *payload, size_t len)
{
    aka_snap_settings_t settings;
    const esp_err_t err = aka_snap_parse_settings(payload, len, &settings);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "bad server settings");
        return err;
    }
    session->settings = settings;
    session->have_settings = true;
    ESP_LOGI(TAG, "server volume=%d muted=%d buffer_ms=%d latency_ms=%d", settings.volume,
             settings.muted, (int)settings.buffer_ms, (int)settings.latency_ms);
    if (settings.muted) {
        aka_snap_play_stop(&session->play);
    }
    aka_snap_volume_server(&session->volume, settings.volume);
    send_report(session);
    refresh(session);
    return ESP_OK;
}

static void unsupported(aka_snap_session_t *session, const char *codec)
{
    ESP_LOGE(TAG, "unsupported codec");
    ESP_LOGE(TAG, "codec=%s", codec);
    session->host.notice(session->host.ctx, "Snapcast: unsupported codec");
}

static esp_err_t on_codec_header(aka_snap_session_t *session, const uint8_t *payload, size_t len)
{
    aka_snap_codec_header_t header;
    esp_err_t err = aka_snap_parse_codec_header(payload, len, &header);
    if (err != ESP_OK) {
        return err;
    }
    end_stream(session);
    err = aka_snap_decoder_open(&header, &session->decoder, &session->format);
    if (err == ESP_OK && !supported_rate(session->format.rate)) {
        ESP_LOGE(TAG, "unsupported rate=%u", (unsigned)session->format.rate);
        aka_snap_decoder_close(session->decoder);
        session->decoder = NULL;
        err = ESP_ERR_NOT_SUPPORTED;
    }
    // A stream that cannot be played leaves the connection up: the server may
    // send another one.
    if (err == ESP_ERR_NO_MEM) {
        ESP_LOGE(TAG, "no memory for the decoder");
        session->host.notice(session->host.ctx, "Snapcast: no memory");
    } else if (err != ESP_OK) {
        unsupported(session, header.codec);
    } else {
        snprintf(session->codec, sizeof(session->codec), "%s", header.codec);
        ESP_LOGI(TAG, "stream codec=%s rate=%u bits=%u", header.codec,
                 (unsigned)session->format.rate, (unsigned)session->format.bits);
        session->host.new_stream(session->host.ctx);
    }
    refresh(session);
    return ESP_OK;
}

static void output_failed(aka_snap_session_t *session, esp_err_t err)
{
    session->retry_us = now_us(session) + RETRY_US;
    if (session->out_failed) {
        return; // said once
    }
    session->out_failed = true;
    ESP_LOGE(TAG, "output rc=%s", esp_err_to_name(err));
    session->host.notice(session->host.ctx,
                         err == ESP_ERR_NO_MEM ? "Snapcast: no memory" : "Snapcast: no audio");
}

static void play_block(void *ctx, const int32_t *frames, size_t n, size_t offset)
{
    aka_snap_session_t *session = ctx;
    if (now_us(session) < session->retry_us) {
        return;
    }
    const int64_t target =
        session->chunk_us + (int64_t)offset * US_PER_S / (int64_t)session->format.rate;
    const esp_err_t err = aka_snap_play_push(&session->play, frames, n, session->format.rate,
                                             session->format.bits, target);
    const bool busy = err == ESP_ERR_INVALID_STATE;
    if (busy && !session->busy) {
        ESP_LOGW(TAG, "audio output is in use");
    }
    session->busy = busy;
    if (err != ESP_OK && !busy) {
        output_failed(session, err);
    } else if (err == ESP_OK && session->play.open) {
        session->out_failed = false;
    }
}

static esp_err_t on_chunk(aka_snap_session_t *session, const uint8_t *payload, size_t len)
{
    aka_snap_chunk_t chunk;
    const esp_err_t err = aka_snap_parse_chunk(payload, len, &chunk);
    if (err != ESP_OK) {
        return err;
    }
    int64_t offset = 0;
    if (session->decoder == NULL || !session->have_settings || session->local_mute
        || session->settings.muted || !aka_snap_clock_offset(&session->clock, &offset)) {
        return ESP_OK;
    }
    const int32_t delay_ms = session->settings.buffer_ms - session->settings.latency_ms;
    session->chunk_us = chunk.stamp_us - offset + (int64_t)delay_ms * US_PER_MS;
    const int64_t ahead = session->chunk_us - now_us(session);
    if (ahead > (int64_t)delay_ms * US_PER_MS + AHEAD_MAX_US) {
        if (!session->far_ahead) {
            ESP_LOGW(TAG, "chunk too far ahead, dropped");
            session->far_ahead = true;
        }
        return ESP_OK;
    }
    session->far_ahead = false;
    lower_volume_first(session);
    if (aka_snap_decoder_decode(session->decoder, chunk.data, chunk.len, play_block, session)
        != ESP_OK) {
        ESP_LOGW(TAG, "damaged chunk");
    }
    refresh(session);
    return ESP_OK;
}

static esp_err_t on_time(aka_snap_session_t *session, const aka_snap_header_t *header,
                         const uint8_t *payload, int64_t received_us)
{
    int64_t c2s = 0;
    const esp_err_t err = aka_snap_parse_time(payload, header->size, &c2s);
    if (err != ESP_OK) {
        return err;
    }
    // Each answer counts, also one that a newer request has overtaken: what it
    // says does not depend on ours, and the clock drops the slow ones itself.
    aka_snap_clock_add(&session->clock, c2s, received_us - header->sent_us);
    return ESP_OK;
}

esp_err_t aka_snap_session_message(aka_snap_session_t *session, const aka_snap_header_t *header,
                                   const uint8_t *payload, int64_t received_us)
{
    switch (header->type) {
    case AKA_SNAP_SERVER_SETTINGS:
        return on_settings(session, payload, header->size);
    case AKA_SNAP_CODEC_HEADER:
        return on_codec_header(session, payload, header->size);
    case AKA_SNAP_WIRE_CHUNK:
        return on_chunk(session, payload, header->size);
    case AKA_SNAP_TIME:
        return on_time(session, header, payload, received_us);
    default:
        return ESP_OK; // stream tags and whatever comes later
    }
}

// ---------------- the tick ----------------

void aka_snap_session_measure(aka_snap_session_t *session, int64_t at_us, uint64_t before,
                              size_t n)
{
    aka_snap_play_measure(&session->play, at_us, before, n);
}

static void log_stats(aka_snap_session_t *session)
{
    const bool open = session->play.open;
    ESP_LOGI(TAG, "stats underruns=%u error_us=%d ppm=%d",
             (unsigned)aka_snap_play_underruns(&session->play),
             open ? (int)session->play.error_us : 0, open ? session->play.ppm : 0);
}

void aka_snap_session_tick(aka_snap_session_t *session)
{
    const int64_t now = now_us(session);
    if (now >= session->time_due_us) {
        send_time(session);
        const bool quick = session->quick_syncs > 0;
        session->quick_syncs -= quick;
        session->time_due_us = now + (quick ? QUICK_SYNC_US : SYNC_US);
    }
    aka_snap_play_idle(&session->play);
    if (now >= session->tick_due_us) {
        session->tick_due_us = now + VOLUME_TICK_US;
        volume_tick(session, aka_snap_session_audible(session));
        send_report(session);
    }
    if (now >= session->stats_due_us) {
        session->stats_due_us = now + STATS_US; // no catching up after a stall
        log_stats(session);
    }
    refresh(session);
}

// ---------------- the stream's name ----------------

// Whether one of the group's clients is `mac`.
static bool in_group(aka_json_t group, const char *mac)
{
    aka_json_t clients;
    aka_json_t walk;
    aka_json_t client;
    if (!aka_json_member(group, "clients", &clients) || !aka_json_array(clients, &walk)) {
        return false;
    }
    while (aka_json_next(&walk, &client)) {
        aka_json_t id;
        char text[AKA_SNAP_MAC_TEXT + 4];
        if (aka_json_member(client, "id", &id) && aka_json_string(id, text, sizeof(text))
            && strcmp(text, mac) == 0) {
            return true;
        }
    }
    return false;
}

bool aka_snap_find_stream(const char *json, size_t len, const char *mac, char *name, size_t size)
{
    aka_json_t root = {.at = json, .end = json + len};
    aka_json_t result;
    aka_json_t server;
    aka_json_t groups;
    aka_json_t walk;
    aka_json_t group;
    if (!aka_json_member(root, "result", &result) || !aka_json_member(result, "server", &server)
        || !aka_json_member(server, "groups", &groups) || !aka_json_array(groups, &walk)) {
        return false;
    }
    while (aka_json_next(&walk, &group)) {
        aka_json_t stream;
        if (in_group(group, mac)) {
            return aka_json_member(group, "stream_id", &stream)
                   && aka_json_string(stream, name, size);
        }
    }
    return false;
}
