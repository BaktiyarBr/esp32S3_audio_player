// The remote control and playback: what the app asks for, the queue, what a
// track needs before it can be heard (metadata, audio key, file address) and
// what the app and the screens are told.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_sp_core_priv.h"
#include "aka_sp_text.h"
#include "esp_log.h"

#define TAG AKA_SP_TAG
#define TOKEN_URL "https://accounts.spotify.com/api/token"
#define RESOLVE_URL "https://api.spotify.com/v1/storage-resolve/files/audio/interactive/"
#define IMAGE_URL "https://i.scdn.co/image/"
#define REFUSED_TEXT "Spotify refused this account"
#define BLOCKED_TEXT "Spotify: turn Bluetooth off"
#define LOAD_WAIT_MS 10000
#define RELOAD_WITHIN_MS 60000 // later, a sudden start would surprise
#define PREV_RESTARTS_MS 3000
#define SKIPS_MAX 3
#define STARVES_MAX 3
#define PUBLISH_MS 1000
#define STARVE_FORGOTTEN_MS 30000 // of sound after a reload
#define HEARD_MS 500 // the position has moved this recently
#define VOLUME_KEY_STEP 6
// Starting a track takes seconds in which nothing is read. What had queued up by
// then is dealt with in this step and the next.
#define STALE_STEPS 2
#define TOKEN_MARGIN_S 60
#define KEY_REQUEST_BYTES (AKA_SP_FILE_BYTES + AKA_SP_GID_BYTES + 4 + 2)
#define HEX_BYTES (2 * AKA_SP_FILE_BYTES + 1)
#define APP_TEXT_MAX 65

static void toast(aka_sp_core_t *core, const char *text)
{
    core->port.toast(core->port.ctx, text);
}

static uint32_t now_ms(const aka_sp_core_t *core)
{
    return aka_sp_core_now(core);
}

// ---------------- telling ----------------

void aka_sp_play_notify(aka_sp_core_t *core, const char *recipient, uint32_t type)
{
    if (!core->welcomed) {
        return;
    }
    aka_sp_own_t own = {
        .ident = core->device_id,
        .name = core->name,
        .number = ++core->frame_number,
        .type = type,
        .volume = aka_sp_volume_to_wire(aka_sp_volume_shown(&core->volume)),
        .active = core->active,
        .active_since = core->active_since,
        .status = core->status,
        .position_ms = core->position_ms,
        .measured_at = core->measured_at,
        .index = (uint32_t)core->index,
        .context = core->context,
        .tracks = &core->tracks,
        .now_ms = aka_sp_core_time(core),
        .recipient = recipient,
    };
    size_t size = aka_sp_spirc_write(&own, core->frame, AKA_SP_FRAME_BYTES);
    if (size == 0) {
        own.tracks = NULL; // too long a list to tell back
        size = aka_sp_spirc_write(&own, core->frame, AKA_SP_FRAME_BYTES);
    }
    if (size == 0) {
        return;
    }
    char uri[AKA_SP_MERCURY_URI_MAX];
    snprintf(uri, sizeof(uri), "hm://remote/user/%s/", core->creds.user);
    (void)aka_sp_core_request(core, AKA_SP_CMD_MERCURY_REQUEST, uri, "SEND", core->frame, size);
}

static void notify(aka_sp_core_t *core)
{
    aka_sp_play_notify(core, NULL, AKA_SP_FRAME_NOTIFY);
}

static void publish(aka_sp_core_t *core)
{
    // A file of the player's own keeps the screens and the keys.
    if (!core->loaded && core->port.local_file(core->port.ctx)) {
        return;
    }
    core->info.position_ms = core->position_ms;
    switch (core->status) {
    case AKA_SP_STATUS_PLAY: core->info.state = AKA_SESSION_PLAYING; break;
    case AKA_SP_STATUS_PAUSE: core->info.state = AKA_SESSION_PAUSED; break;
    case AKA_SP_STATUS_LOADING:
        core->info.state = core->start_paused ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING;
        break;
    default: core->info.state = AKA_SESSION_STOPPED; break;
    }
    core->published_at = now_ms(core);
    core->port.publish(core->port.ctx, &core->info);
}

static void set_status(aka_sp_core_t *core, aka_sp_status_t status, uint32_t position_ms)
{
    core->status = status;
    core->position_ms = position_ms;
    core->measured_at = aka_sp_core_time(core);
}

// ---------------- letting go ----------------

static void drop(aka_sp_core_t *core)
{
    if (core->loaded) {
        core->port.stop(core->port.ctx);
        core->loaded = false;
    }
    core->load = AKA_SP_LOAD_NONE;
    core->reload = false;
}

void aka_sp_play_halt(aka_sp_core_t *core)
{
    drop(core);
    set_status(core, AKA_SP_STATUS_STOP, 0);
    core->port.publish(core->port.ctx, NULL);
}

// Stops and says why, to the user and to the app.
static void give_up(aka_sp_core_t *core, const char *text)
{
    aka_sp_play_halt(core);
    toast(core, text);
    notify(core);
}

void aka_sp_play_reset(aka_sp_core_t *core)
{
    if (core->loaded || core->load != AKA_SP_LOAD_NONE || core->reload) {
        aka_sp_play_halt(core);
    }
    aka_sp_tracks_free(&core->tracks);
    core->index = 0;
    core->context[0] = '\0';
    core->active = false;
    core->active_since = 0;
    core->status = AKA_SP_STATUS_STOP;
    core->position_ms = 0;
    core->has_key = false;
    core->failures = 0;
    core->starved = 0;
    memset(core->key, 0, sizeof(core->key));
    memset(core->token, 0, sizeof(core->token));
}

// The key was refused, or it does not open the file: nothing is tried around
// that. One line, one message, and the player stays usable.
static void refused(aka_sp_core_t *core, int code)
{
    ESP_LOGW(TAG, REFUSED_TEXT ", audio key code=%d", code);
    core->has_key = false;
    memset(core->key, 0, sizeof(core->key));
    give_up(core, REFUSED_TEXT);
}

// ---------------- loading ----------------

static void start_load(aka_sp_core_t *core, uint32_t position_ms, bool paused);

// A track that cannot be played is passed over, but not the whole list.
static void skip(aka_sp_core_t *core)
{
    if (++core->failures < SKIPS_MAX && core->index + 1 < core->tracks.count) {
        toast(core, "Spotify: track not available");
        core->index++;
        start_load(core, 0, core->start_paused);
        return;
    }
    give_up(core, "Spotify: track not available");
}

static void start_load(aka_sp_core_t *core, uint32_t position_ms, bool paused)
{
    drop(core);
    uint8_t gid[AKA_SP_GID_BYTES];
    core->start_paused = paused;
    if (!aka_sp_tracks_get(&core->tracks, core->index, gid, &core->episode)) {
        skip(core);
        return;
    }
    char hex[2 * AKA_SP_GID_BYTES + 1];
    aka_sp_hex(gid, sizeof(gid), hex);
    char uri[AKA_SP_MERCURY_URI_MAX];
    snprintf(uri, sizeof(uri), "hm://metadata/3/%s/%s", core->episode ? "episode" : "track",
             hex);
    core->meta_sequence =
        aka_sp_core_request(core, AKA_SP_CMD_MERCURY_REQUEST, uri, "GET", NULL, 0);
    if (core->meta_sequence == 0) {
        give_up(core, "Spotify: not connected");
        return;
    }
    set_status(core, AKA_SP_STATUS_LOADING, position_ms);
    core->load = AKA_SP_LOAD_META;
    core->load_at = now_ms(core);
    notify(core);
}

// Letters and digits only: they go into a form as they are.
static bool plain(const char *text)
{
    const size_t len = strlen(text);
    return len > 0
           && strspn(text, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ")
                  == len;
}

// A token of the user's own developer application. NULL on success, else why not.
static const char *fetch_token(aka_sp_core_t *core)
{
    if (core->token[0] != '\0' && (int32_t)(core->token_until - now_ms(core)) > 0) {
        return NULL;
    }
    core->token[0] = '\0';
    char id[APP_TEXT_MAX] = "";
    char secret[APP_TEXT_MAX] = "";
    if (!core->port.app_key(core->port.ctx, id, sizeof(id), secret, sizeof(secret))
        || !plain(id) || !plain(secret)) {
        return "Spotify: set spotify_id and spotify_secret";
    }
    char body[2 * APP_TEXT_MAX + 80];
    snprintf(body, sizeof(body), "grant_type=client_credentials&client_id=%s&client_secret=%s",
             id, secret);
    memset(secret, 0, sizeof(secret));
    const aka_sp_https_t request = {.post = true, .url = TOKEN_URL, .body = body};
    int status = 0;
    size_t len = 0;
    const bool answered = core->port.https(core->port.ctx, &request, &status, core->reply,
                                           AKA_SP_REPLY_BYTES, &len);
    memset(body, 0, sizeof(body));
    if (!answered) {
        return "Spotify: no connection";
    }
    const char *json = (const char *)core->reply;
    uint32_t seconds = 0;
    if (status != 200
        || !aka_sp_json_string(json, len, "access_token", 0, core->token, sizeof(core->token))
        || !aka_sp_json_uint(json, len, "expires_in", &seconds) || seconds <= TOKEN_MARGIN_S
        || seconds > 24 * 3600) {
        core->token[0] = '\0';
        ESP_LOGW(TAG, "no token, status=%d", status);
        return "Spotify: app key refused";
    }
    core->token_until = now_ms(core) + (seconds - TOKEN_MARGIN_S) * 1000u;
    memset(core->reply, 0, len);
    return NULL;
}

// The CDN address of the file into core->url. NULL on success, else why not.
static const char *resolve_file(aka_sp_core_t *core)
{
    const char *why = fetch_token(core);
    if (why != NULL) {
        return why;
    }
    char hex[HEX_BYTES];
    aka_sp_hex(core->meta.file, sizeof(core->meta.file), hex);
    char url[sizeof(RESOLVE_URL) + HEX_BYTES + 32];
    snprintf(url, sizeof(url), RESOLVE_URL "%s?alt=json&product=9", hex);
    const aka_sp_https_t request = {.url = url, .bearer = core->token};
    int status = 0;
    size_t len = 0;
    if (!core->port.https(core->port.ctx, &request, &status, core->reply, AKA_SP_REPLY_BYTES,
                          &len)) {
        return "Spotify: no connection";
    }
    if (status == 401 || status == 403) {
        ESP_LOGW(TAG, "no file address, status=%d", status);
        core->token[0] = '\0';
        return "Spotify: app key refused";
    }
    if (status != 200
        || !aka_sp_json_string((const char *)core->reply, len, "cdnurl", 0, core->url,
                               sizeof(core->url))
        || strncmp(core->url, "https://", 8) != 0) {
        ESP_LOGW(TAG, "no file address, status=%d", status);
        return "Spotify: no file address";
    }
    return NULL;
}

// Without a cover the track plays all the same.
static void fetch_cover(aka_sp_core_t *core)
{
    if (!core->meta.has_cover) {
        return;
    }
    char hex[HEX_BYTES];
    aka_sp_hex(core->meta.cover, sizeof(core->meta.cover), hex);
    char url[sizeof(IMAGE_URL) + HEX_BYTES];
    snprintf(url, sizeof(url), IMAGE_URL "%s", hex);
    const aka_sp_https_t request = {.url = url};
    int status = 0;
    size_t len = 0;
    if (core->port.https(core->port.ctx, &request, &status, core->reply, AKA_SP_REPLY_BYTES,
                         &len)
        && status == 200) {
        core->info.has_cover =
            core->port.cover(core->port.ctx, core->reply, len, core->info.cover);
    }
}

static void hand_over(aka_sp_core_t *core);

// A file of the player's own that is there now was picked by the user after the
// app's last command, which stopped what played before: the pick wins.
static bool may_start(void *arg)
{
    const aka_sp_core_t *core = arg;
    return !core->port.local_file(core->port.ctx);
}

// The key and the names are there: the address, the cover and then sound.
static void start_track(aka_sp_core_t *core)
{
    core->load = AKA_SP_LOAD_NONE;
    const char *why = resolve_file(core);
    if (why != NULL) {
        give_up(core, why);
        return;
    }
    fetch_cover(core);
    if (core->start_paused) {
        // Nothing is given to the player, which would let a moment of it be
        // heard: resuming loads it again from here.
        memset(core->url, 0, sizeof(core->url));
        core->failures = 0;
        set_status(core, AKA_SP_STATUS_PAUSE, core->position_ms);
        publish(core);
        notify(core);
        return;
    }
    const aka_sp_play_result_t result =
        core->port.play(core->port.ctx, core->url, core->key, &core->info, core->position_ms,
                        may_start, core);
    memset(core->url, 0, sizeof(core->url));
    if (result == AKA_SP_PLAY_TAKEN) {
        core->stale = STALE_STEPS;
        hand_over(core);
        return;
    }
    if (result == AKA_SP_PLAY_REFUSED) {
        refused(core, -1);
        return;
    }
    if (result == AKA_SP_PLAY_BLOCKED) {
        give_up(core, BLOCKED_TEXT);
        return;
    }
    if (result != AKA_SP_PLAY_OK) {
        give_up(core, "Spotify: download failed");
        return;
    }
    core->loaded = true;
    core->failures = 0;
    set_status(core, AKA_SP_STATUS_PLAY, core->position_ms);
    core->begun_ms = core->position_ms;
    core->seen_ms = core->position_ms;
    core->moved_at = now_ms(core) - HEARD_MS;
    publish(core);
    notify(core);
}

// Starting takes seconds, however it ends. A file picked meanwhile makes what
// has queued up by now older than the pick.
static void begin(aka_sp_core_t *core)
{
    const bool had = core->port.local_file(core->port.ctx);
    start_track(core);
    if (!had && core->port.local_file(core->port.ctx)) {
        core->stale = STALE_STEPS;
    }
}

static void request_key(aka_sp_core_t *core)
{
    uint8_t request[KEY_REQUEST_BYTES] = {0};
    memcpy(request, core->meta.file, AKA_SP_FILE_BYTES);
    memcpy(request + AKA_SP_FILE_BYTES, core->meta.gid, AKA_SP_GID_BYTES);
    const uint32_t sequence = ++core->key_sequence;
    uint8_t *at = request + AKA_SP_FILE_BYTES + AKA_SP_GID_BYTES;
    at[0] = (uint8_t)(sequence >> 24);
    at[1] = (uint8_t)(sequence >> 16);
    at[2] = (uint8_t)(sequence >> 8);
    at[3] = (uint8_t)sequence;
    if (!aka_sp_ap_send(&core->ap, AKA_SP_CMD_AUDIO_KEY_REQUEST, request, sizeof(request))) {
        give_up(core, "Spotify: not connected");
        return;
    }
    core->load = AKA_SP_LOAD_KEY;
    core->load_at = now_ms(core);
}

void aka_sp_play_meta(aka_sp_core_t *core, const aka_sp_mercury_message_t *message)
{
    if (core->load != AKA_SP_LOAD_META) {
        return;
    }
    core->load = AKA_SP_LOAD_NONE;
    aka_sp_meta_t meta;
    if (message->status >= 400 || message->parts == 0
        || aka_sp_meta_read(message->part[0], message->part_len[0], core->episode,
                            core->country, &meta)
               != AKA_SP_META_OK) {
        skip(core);
        return;
    }
    const bool same = core->has_key && memcmp(meta.file, core->meta.file, sizeof(meta.file)) == 0;
    core->meta = meta;
    core->info = (aka_session_info_t){.source = AKA_SP_SOURCE, .duration_ms = meta.duration_ms};
    snprintf(core->info.title, sizeof(core->info.title), "%s", meta.title);
    snprintf(core->info.artist, sizeof(core->info.artist), "%s", meta.artist);
    snprintf(core->info.album, sizeof(core->info.album), "%s", meta.album);
    snprintf(core->info.format, sizeof(core->info.format), "Vorbis %u", (unsigned)meta.kbps);
    if (same) {
        begin(core);
        return;
    }
    core->has_key = false;
    request_key(core);
}

void aka_sp_play_key(aka_sp_core_t *core, bool ok, const uint8_t *data, size_t len)
{
    if (core->load != AKA_SP_LOAD_KEY || len < 4) {
        return;
    }
    const uint32_t sequence = (uint32_t)data[0] << 24 | (uint32_t)data[1] << 16
                              | (uint32_t)data[2] << 8 | data[3];
    if (sequence != core->key_sequence) {
        return;
    }
    core->load = AKA_SP_LOAD_NONE;
    if (!ok) {
        refused(core, len >= 6 ? data[4] << 8 | data[5] : -1);
        return;
    }
    if (len < 4 + AKA_SP_KEY_BYTES) {
        refused(core, -1);
        return;
    }
    memcpy(core->key, data + 4, AKA_SP_KEY_BYTES);
    core->has_key = true;
    begin(core);
}

// ---------------- what the user does ----------------

// A command for sound that was given before the user picked a file, and is only
// read now, is not to stop that file.
static bool outdated(const aka_sp_core_t *core)
{
    return core->stale > 0 && core->port.local_file(core->port.ctx);
}

static void become_active(aka_sp_core_t *core)
{
    if (!core->active) {
        core->active = true;
        core->active_since = aka_sp_core_time(core);
    }
}

static void jump(aka_sp_core_t *core, size_t index, bool paused)
{
    core->index = index;
    core->failures = 0;
    core->starved = 0;
    start_load(core, 0, paused);
}

static bool paused_now(const aka_sp_core_t *core)
{
    return core->status == AKA_SP_STATUS_PAUSE
           || (core->status == AKA_SP_STATUS_LOADING && core->start_paused);
}

static void set_paused(aka_sp_core_t *core, bool pause)
{
    if (!pause && !core->loaded && core->tracks.count > 0) {
        if (outdated(core)) {
            notify(core);
            return;
        }
        core->port.hush(core->port.ctx); // the user or the app wants this track now
    }
    if (core->load != AKA_SP_LOAD_NONE || core->reload) {
        core->start_paused = pause;
        return;
    }
    if (core->loaded) {
        const uint32_t at = core->port.position_ms(core->port.ctx);
        if (core->port.pause(core->port.ctx, pause)) {
            set_status(core, pause ? AKA_SP_STATUS_PAUSE : AKA_SP_STATUS_PLAY, at);
            publish(core);
            notify(core);
            return;
        }
        drop(core); // the player has lost it: load it again below
        core->position_ms = at;
    }
    if (!pause && core->tracks.count > 0) {
        become_active(core);
        core->failures = 0;
        start_load(core, core->position_ms, false);
    }
}

static void seek(aka_sp_core_t *core, uint32_t ms)
{
    if (core->loaded && core->port.seek(core->port.ctx, ms)) {
        core->seen_ms = ms;
        core->begun_ms = ms;
        set_status(core, core->status, ms);
        publish(core);
    } else {
        set_status(core, core->status, ms);
        if (core->status == AKA_SP_STATUS_PAUSE) {
            publish(core);
        }
    }
    notify(core);
}

static void next(aka_sp_core_t *core)
{
    if (core->index + 1 < core->tracks.count) {
        jump(core, core->index + 1, paused_now(core));
        return;
    }
    aka_sp_play_halt(core);
    notify(core);
}

static void previous(aka_sp_core_t *core)
{
    if (core->position_ms <= PREV_RESTARTS_MS && core->index > 0) {
        jump(core, core->index - 1, paused_now(core));
    } else {
        seek(core, 0);
    }
}

static void set_level(aka_sp_core_t *core, int level)
{
    core->port.set_volume(core->port.ctx, level);
    aka_sp_volume_got(&core->volume, core->port.volume(core->port.ctx));
}

// Next or previous from the app after the playing had ended for good: like play,
// it asks for sound.
static void hush_to_restart(aka_sp_core_t *core, bool there_is_one)
{
    if (core->status == AKA_SP_STATUS_STOP && there_is_one && !outdated(core)) {
        core->port.hush(core->port.ctx);
    }
}

// A volume that the app asks for.
static void remote_volume(aka_sp_core_t *core, int level)
{
    const int now = aka_sp_volume_remote(&core->volume, level);
    if (now >= 0) {
        set_level(core, now);
    }
    core->shown = aka_sp_volume_shown(&core->volume);
    notify(core);
}

// ---------------- what the app sends ----------------

static void take_list(aka_sp_core_t *core, const aka_sp_frame_t *frame)
{
    if (frame->state == NULL
        || !aka_sp_tracks_take(&core->tracks, frame->state, frame->state_len)) {
        aka_sp_tracks_free(&core->tracks);
    }
    snprintf(core->context, sizeof(core->context), "%s", frame->context);
    core->index = frame->index < core->tracks.count ? frame->index : 0;
}

static void load(aka_sp_core_t *core, const aka_sp_frame_t *frame)
{
    const bool sound = frame->status == AKA_SP_STATUS_PLAY;
    if (sound && outdated(core)) {
        notify(core);
        return;
    }
    become_active(core);
    drop(core);
    take_list(core, frame);
    if (core->tracks.count == 0) {
        aka_sp_play_halt(core);
        notify(core);
        return;
    }
    // The app wants the sound here, so what the user picks from now on is told
    // apart by being there at all. Moved here paused, it stops nothing.
    if (sound) {
        core->port.hush(core->port.ctx);
    }
    core->failures = 0;
    core->starved = 0;
    start_load(core, frame->position_ms, !sound);
}

// Another device took over: this one stops and keeps quiet.
static void hand_over(aka_sp_core_t *core)
{
    core->position_ms = core->loaded ? core->port.position_ms(core->port.ctx) : core->position_ms;
    drop(core);
    core->active = false;
    set_status(core, AKA_SP_STATUS_PAUSE, core->position_ms);
    core->port.publish(core->port.ctx, NULL);
    notify(core);
}

void aka_sp_play_frame(aka_sp_core_t *core, const uint8_t *data, size_t len)
{
    aka_sp_frame_t frame;
    if (!aka_sp_spirc_read(data, len, core->device_id, &frame) || !frame.for_us) {
        return;
    }
    // A level just set on the player is the one to compare the app's with.
    aka_sp_volume_sync(&core->volume, core->port.volume(core->port.ctx));
    switch (frame.type) {
    case AKA_SP_FRAME_HELLO:
    case AKA_SP_FRAME_PROBE:
        aka_sp_play_notify(core, frame.ident, AKA_SP_FRAME_NOTIFY);
        break;
    case AKA_SP_FRAME_NOTIFY:
        if (core->active && frame.sender_active
            && frame.sender_active_since >= core->active_since) {
            hand_over(core);
        }
        break;
    case AKA_SP_FRAME_LOAD: load(core, &frame); break;
    case AKA_SP_FRAME_REPLACE:
        take_list(core, &frame);
        notify(core);
        break;
    case AKA_SP_FRAME_PLAY: set_paused(core, false); break;
    case AKA_SP_FRAME_PAUSE: set_paused(core, true); break;
    case AKA_SP_FRAME_PLAY_PAUSE: set_paused(core, !paused_now(core)); break;
    case AKA_SP_FRAME_SEEK: seek(core, frame.seek_ms); break;
    case AKA_SP_FRAME_NEXT:
        hush_to_restart(core, core->index + 1 < core->tracks.count);
        next(core);
        break;
    case AKA_SP_FRAME_PREV:
        hush_to_restart(core, core->index > 0);
        previous(core);
        break;
    case AKA_SP_FRAME_VOLUME:
        remote_volume(core, aka_sp_volume_from_wire(frame.volume));
        break;
    case AKA_SP_FRAME_VOLUME_UP:
        remote_volume(core, aka_sp_volume_shown(&core->volume) + VOLUME_KEY_STEP);
        break;
    case AKA_SP_FRAME_VOLUME_DOWN:
        remote_volume(core, aka_sp_volume_shown(&core->volume) - VOLUME_KEY_STEP);
        break;
    case AKA_SP_FRAME_SHUFFLE: // not offered: the answer says it is off
    case AKA_SP_FRAME_REPEAT: notify(core); break;
    default: break;
    }
}

// ---------------- what the player does ----------------

static void starved(aka_sp_core_t *core)
{
    core->loaded = false;
    if (++core->starved <= STARVES_MAX) {
        start_load(core, core->position_ms, false);
        return;
    }
    set_status(core, AKA_SP_STATUS_PAUSE, core->position_ms);
    core->port.publish(core->port.ctx, NULL);
    toast(core, "Spotify: connection too slow");
    notify(core);
}

void aka_sp_core_event(aka_sp_core_t *core, aka_sp_event_t event, uint32_t value)
{
    switch (event) {
    case AKA_SP_EVENT_PLAY_PAUSE: set_paused(core, !paused_now(core)); break;
    case AKA_SP_EVENT_NEXT: next(core); break;
    case AKA_SP_EVENT_PREV: previous(core); break;
    case AKA_SP_EVENT_SEEK: seek(core, value); break;
    case AKA_SP_EVENT_PAUSED:
    case AKA_SP_EVENT_RESUMED:
        // Also heard after our own pause and resume: then nothing is new.
        if (core->loaded
            && core->status
                   != (event == AKA_SP_EVENT_PAUSED ? AKA_SP_STATUS_PAUSE : AKA_SP_STATUS_PLAY)) {
            set_status(core,
                       event == AKA_SP_EVENT_PAUSED ? AKA_SP_STATUS_PAUSE : AKA_SP_STATUS_PLAY,
                       core->port.position_ms(core->port.ctx));
            publish(core);
            notify(core);
        }
        break;
    case AKA_SP_EVENT_ENDED:
        if (core->loaded) {
            core->loaded = false;
            next(core);
        }
        break;
    case AKA_SP_EVENT_STARVED:
        if (core->loaded) {
            starved(core);
        }
        break;
    case AKA_SP_EVENT_TAKEN:
        if (core->loaded) {
            core->loaded = false;
            set_status(core, AKA_SP_STATUS_PAUSE, core->position_ms);
            core->port.publish(core->port.ctx, NULL);
            notify(core);
        }
        break;
    case AKA_SP_EVENT_LOCAL:
        // With our track in the player, its closing tells (TAKEN). Without it
        // (paused, loading or waiting to load) this is all there is to hear.
        if (core->active && !core->loaded && core->status != AKA_SP_STATUS_STOP) {
            hand_over(core);
        }
        break;
    case AKA_SP_EVENT_BLOCKED:
        if (core->loaded || core->load != AKA_SP_LOAD_NONE || core->reload) {
            give_up(core, BLOCKED_TEXT);
        }
        break;
    }
}

// ---------------- timers ----------------

static void volume_step(aka_sp_core_t *core)
{
    const uint32_t now = now_ms(core);
    const bool heard = core->loaded && core->status == AKA_SP_STATUS_PLAY
                       && now - core->moved_at < HEARD_MS;
    const int level = aka_sp_volume_step(&core->volume, core->port.volume(core->port.ctx),
                                         heard, now);
    if (level >= 0) {
        set_level(core, level);
    }
    const int shown = aka_sp_volume_shown(&core->volume);
    if (shown != core->shown) {
        core->shown = shown; // set on the player: the app hears of it
        notify(core);
    }
}

void aka_sp_play_step(aka_sp_core_t *core)
{
    const uint32_t now = now_ms(core);
    if (core->load != AKA_SP_LOAD_NONE && now - core->load_at > LOAD_WAIT_MS) {
        ESP_LOGW(TAG, "no answer to %s",
                 core->load == AKA_SP_LOAD_KEY ? "the key request" : "the metadata request");
        give_up(core, "Spotify: no answer");
    }
    if (core->reload && now - core->lost_at > RELOAD_WITHIN_MS) {
        core->reload = false;
        set_status(core, AKA_SP_STATUS_PAUSE, core->position_ms);
        if (core->info.title[0] != '\0') {
            publish(core);
        }
    }
    if (core->reload && core->welcomed) {
        start_load(core, core->position_ms, core->start_paused);
    }
    if (core->loaded && core->status == AKA_SP_STATUS_PLAY) {
        const uint32_t at = core->port.position_ms(core->port.ctx);
        if (at != core->seen_ms) {
            core->seen_ms = at;
            core->moved_at = now;
        }
        set_status(core, AKA_SP_STATUS_PLAY, at);
        if (at > core->begun_ms + STARVE_FORGOTTEN_MS) {
            core->starved = 0;
        }
        if (now - core->published_at >= PUBLISH_MS) {
            publish(core);
        }
    }
    volume_step(core);
}
