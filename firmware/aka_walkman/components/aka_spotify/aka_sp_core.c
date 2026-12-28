// The connection to an access point: which one, the login, the packets that come
// in and what is done when it is lost.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_sp_core_priv.h"
#include "aka_sp_mem.h"
#include "aka_sp_text.h"
#include "esp_log.h"

#define TAG AKA_SP_TAG
#define RESOLVE_URL "https://apresolve.spotify.com/?type=accesspoint"
#define HOST_SUFFIX ".spotify.com"
#define RETRY_FIRST_MS 5000
#define RETRY_MAX_MS 60000
#define SILENCE_MS (130 * 1000) // the server pings about every two minutes
#define LOGIN_WAIT_MS 15000
#define REFUSALS_MAX 3
#define PACKETS_PER_STEP 16

uint32_t aka_sp_core_now(const aka_sp_core_t *core)
{
    return core->port.now_ms(core->port.ctx);
}

int64_t aka_sp_core_time(const aka_sp_core_t *core)
{
    return core->clock_offset + (int64_t)aka_sp_core_now(core);
}

static void toast(aka_sp_core_t *core, const char *text)
{
    core->port.toast(core->port.ctx, text);
}

static void disconnect(aka_sp_core_t *core)
{
    if (core->connected) {
        core->port.disconnect(core->port.ctx);
    }
    core->connected = false;
    core->welcomed = false;
    core->ap.secure = false;
    // What was on its way is asked for again after the next login.
    if (core->load != AKA_SP_LOAD_NONE) {
        core->reload = true;
        core->lost_at = aka_sp_core_now(core);
    }
    core->load = AKA_SP_LOAD_NONE;
    aka_sp_mercury_reset(&core->mercury);
}

// Gives up the login: only visible on the network until the app logs in again.
static void log_out(aka_sp_core_t *core, bool forget)
{
    aka_sp_play_reset(core);
    disconnect(core);
    memset(&core->creds, 0, sizeof(core->creds));
    core->state = AKA_SP_LOGGED_OUT;
    core->refusals = 0;
    core->unsaved = false;
    if (forget) {
        memset(&core->kept, 0, sizeof(core->kept));
        core->port.save(core->port.ctx, NULL);
    }
}

static void keep(aka_sp_core_t *core)
{
    core->unsaved = false;
    core->kept = core->creds;
    core->port.save(core->port.ctx, &core->creds);
}

// A login that the server does not want. Only the refused user's own stored
// login goes: anyone at home can try one of theirs.
static void refuse_out(aka_sp_core_t *core)
{
    log_out(core,
            core->kept.auth_len == 0 || strcmp(core->kept.user, core->creds.user) == 0);
}

// The connection is of no more use: again later, waiting longer each time. What
// plays goes on as long as its data is there.
static void retry(aka_sp_core_t *core)
{
    disconnect(core);
    core->state = AKA_SP_CONNECTING;
    core->retry_at = aka_sp_core_now(core) + core->retry_ms;
    core->retry_ms *= 2;
    core->retry_ms = core->retry_ms > RETRY_MAX_MS ? RETRY_MAX_MS : core->retry_ms;
}

static void login_refused(aka_sp_core_t *core, int code)
{
    if (code == AKA_SP_LOGIN_PREMIUM_REQUIRED) {
        ESP_LOGW(TAG, "premium required");
        toast(core, "spotify: premium required");
        refuse_out(core);
        return;
    }
    if (code == AKA_SP_LOGIN_BAD_CREDENTIALS) {
        ESP_LOGW(TAG, "login revoked");
        toast(core, "Spotify: log in again");
        refuse_out(core);
        return;
    }
    if (code == AKA_SP_LOGIN_TRY_ANOTHER_AP) {
        core->host++;
        retry(core);
        return;
    }
    ESP_LOGW(TAG, "login failed code=%d", code);
    if (++core->refusals >= REFUSALS_MAX) {
        toast(core, "Spotify: login failed");
        log_out(core, false); // kept: it may work after a restart of the mode
        return;
    }
    retry(core);
}

// "name.spotify.com:port" and nothing else: the list comes from outside.
static bool usable_host(const char *host)
{
    const char *colon = strrchr(host, ':');
    const size_t suffix = sizeof(HOST_SUFFIX) - 1;
    if (colon == NULL || (size_t)(colon - host) <= suffix
        || memcmp(colon - suffix, HOST_SUFFIX, suffix) != 0) {
        return false;
    }
    const size_t name = (size_t)(colon - host);
    const size_t port = strlen(colon + 1);
    return strspn(host, "abcdefghijklmnopqrstuvwxyz0123456789-.") == name && port > 0
           && port <= 5 && strspn(colon + 1, "0123456789") == port;
}

static void resolve(aka_sp_core_t *core)
{
    core->host = 0;
    core->host_count = 0;
    const aka_sp_https_t request = {.url = RESOLVE_URL};
    int status = 0;
    size_t len = 0;
    if (!core->port.https(core->port.ctx, &request, &status, core->reply, AKA_SP_REPLY_BYTES,
                          &len)
        || status != 200) {
        ESP_LOGW(TAG, "no access point list, status=%d", status);
        return;
    }
    static const char *const KEYS[] = {"accesspoint", "ap_list"};
    const char *json = (const char *)core->reply;
    for (size_t k = 0; k < 2 && core->host_count == 0; k++) {
        for (size_t i = 0; core->host_count < AKA_SP_HOSTS && i < 8; i++) {
            char *host = core->hosts[core->host_count];
            if (!aka_sp_json_string(json, len, KEYS[k], i, host, AKA_SP_HOST_MAX)) {
                break;
            }
            core->host_count += usable_host(host) ? 1 : 0;
        }
    }
}

// Connects, exchanges keys and sends the login; the answer comes as a packet.
static void connect(aka_sp_core_t *core)
{
    if (core->host >= core->host_count) {
        resolve(core);
    }
    if (core->host >= core->host_count) {
        retry(core);
        return;
    }
    aka_sp_io_t io = {0};
    if (!core->port.connect(core->port.ctx, core->hosts[core->host], &io)) {
        core->host++;
        retry(core);
        return;
    }
    core->connected = true;
    int code = -1;
    if (!aka_sp_ap_handshake(&core->ap, &io, core->packet, &code)) {
        ESP_LOGW(TAG, "key exchange failed code=%d", code);
        core->host++;
        if (code >= 0) {
            login_refused(core, code);
        } else {
            retry(core);
        }
        return;
    }
    if (!aka_sp_ap_login(&core->ap, &core->creds, core->device_id)) {
        retry(core);
        return;
    }
    core->heard_at = aka_sp_core_now(core);
    core->login_at = core->heard_at;
}

uint64_t aka_sp_core_request(aka_sp_core_t *core, uint8_t command, const char *uri,
                             const char *method, const void *part, size_t len)
{
    if (!core->welcomed) {
        return 0;
    }
    const uint64_t sequence = core->sequence++;
    const size_t size = aka_sp_mercury_request(core->request, AKA_SP_AP_PAYLOAD_MAX, sequence,
                                               uri, method, part, len);
    if (size == 0 || !aka_sp_ap_send(&core->ap, command, core->request, size)) {
        return 0;
    }
    return sequence;
}

static void subscribe(aka_sp_core_t *core)
{
    char uri[AKA_SP_MERCURY_URI_MAX];
    snprintf(uri, sizeof(uri), "hm://remote/user/%s/", core->creds.user);
    core->subscribed =
        aka_sp_core_request(core, AKA_SP_CMD_MERCURY_SUBSCRIBE, uri, "SUB", NULL, 0);
}

static void welcome(aka_sp_core_t *core, const uint8_t *data, size_t len)
{
    aka_sp_creds_t reusable;
    if (!aka_sp_ap_welcome(data, len, &reusable)) {
        retry(core);
        return;
    }
    core->creds = reusable;
    memset(&reusable, 0, sizeof(reusable));
    if (core->kept.auth_len > 0 && strcmp(core->kept.user, core->creds.user) != 0) {
        core->unsaved = true;
    } else if (memcmp(&core->kept, &core->creds, sizeof(core->kept)) != 0) {
        keep(core);
    }
    core->welcomed = true;
    core->state = AKA_SP_ONLINE;
    core->retry_ms = RETRY_FIRST_MS;
    core->refusals = 0;
    ESP_LOGI(TAG, "logged in");
    subscribe(core);
}

// The account's product, out of the server's XML.
static void product(aka_sp_core_t *core, const uint8_t *data, size_t len)
{
    static const char OPEN[] = "<type>";
    const size_t open = sizeof(OPEN) - 1;
    for (size_t i = 0; i + open < len; i++) {
        if (memcmp(data + i, OPEN, open) != 0) {
            continue;
        }
        const size_t left = len - i - open;
        if (left < 8 || memcmp(data + i + open, "premium<", 8) != 0) {
            login_refused(core, AKA_SP_LOGIN_PREMIUM_REQUIRED);
        } else if (core->unsaved) {
            keep(core);
        }
        return;
    }
}

// The server's time, which the app compares ours with.
static void ping(aka_sp_core_t *core, const uint8_t *data, size_t len)
{
    if (len >= 4) {
        const uint32_t seconds = (uint32_t)data[0] << 24 | (uint32_t)data[1] << 16
                                 | (uint32_t)data[2] << 8 | data[3];
        core->clock_offset = (int64_t)seconds * 1000 - (int64_t)aka_sp_core_now(core);
    }
    if (!aka_sp_ap_send(&core->ap, AKA_SP_CMD_PONG, data, len)) {
        retry(core);
    }
}

static void mercury(aka_sp_core_t *core, const uint8_t *data, size_t len)
{
    aka_sp_mercury_message_t message;
    if (!aka_sp_mercury_take(&core->mercury, data, len, &message)) {
        return;
    }
    char prefix[AKA_SP_MERCURY_URI_MAX];
    snprintf(prefix, sizeof(prefix), "hm://remote/user/%s/", core->creds.user);
    if (strncmp(message.uri, prefix, strlen(prefix)) == 0 && message.sequence != core->subscribed
        && message.parts > 0 && message.status < 400) {
        aka_sp_play_frame(core, message.part[0], message.part_len[0]);
    } else if (core->subscribed != 0 && message.sequence == core->subscribed) {
        core->subscribed = 0;
        aka_sp_play_notify(core, NULL, AKA_SP_FRAME_HELLO);
    } else if (core->load == AKA_SP_LOAD_META && message.sequence == core->meta_sequence) {
        aka_sp_play_meta(core, &message);
    }
}

static void packet(aka_sp_core_t *core, uint8_t command, const uint8_t *data, size_t len)
{
    core->heard_at = aka_sp_core_now(core);
    switch (command) {
    case AKA_SP_CMD_WELCOME: welcome(core, data, len); break;
    case AKA_SP_CMD_LOGIN_FAILED: login_refused(core, aka_sp_ap_login_error(data, len)); break;
    case AKA_SP_CMD_PING: ping(core, data, len); break;
    case AKA_SP_CMD_PRODUCT_INFO: product(core, data, len); break;
    case AKA_SP_CMD_COUNTRY:
        if (len == 2) {
            memcpy(core->country, data, 2);
        }
        break;
    case AKA_SP_CMD_AUDIO_KEY: aka_sp_play_key(core, true, data, len); break;
    case AKA_SP_CMD_AUDIO_KEY_ERROR: aka_sp_play_key(core, false, data, len); break;
    case AKA_SP_CMD_MERCURY_REQUEST:
    case AKA_SP_CMD_MERCURY_SUBSCRIBE:
    case AKA_SP_CMD_MERCURY_EVENT: mercury(core, data, len); break;
    default: break; // licence, legacy welcome and the like
    }
}

static void receive(aka_sp_core_t *core, uint32_t wait_ms)
{
    for (int i = 0; i < PACKETS_PER_STEP && core->connected; i++) {
        uint8_t command = 0;
        const uint8_t *data = NULL;
        size_t len = 0;
        const int got = aka_sp_ap_receive(&core->ap, i == 0 ? wait_ms : 0, &command, &data, &len);
        if (got < 0) {
            ESP_LOGW(TAG, "connection lost");
            retry(core);
            return;
        }
        if (got == 0) {
            break;
        }
        packet(core, command, data, len);
    }
    if (!core->connected) {
        return;
    }
    const uint32_t now = aka_sp_core_now(core);
    if (now - core->heard_at > SILENCE_MS
        || (!core->welcomed && now - core->login_at > LOGIN_WAIT_MS)) {
        ESP_LOGW(TAG, "no answer from the server");
        retry(core);
    }
}

aka_sp_core_t *aka_sp_core_new(const aka_sp_port_t *port, const char *device_id,
                               const char *name)
{
    aka_sp_core_t *core = aka_sp_calloc(1, sizeof(*core));
    if (core == NULL) {
        return NULL;
    }
    // Big blocks: malloc gives them from PSRAM.
    core->packet = aka_sp_malloc(AKA_SP_AP_BUFFER_BYTES);
    core->frame = aka_sp_malloc(AKA_SP_FRAME_BYTES);
    core->request = aka_sp_malloc(AKA_SP_AP_PAYLOAD_MAX);
    core->reply = aka_sp_malloc(AKA_SP_REPLY_BYTES);
    core->port = *port;
    if (core->packet == NULL || core->frame == NULL || core->request == NULL
        || core->reply == NULL) {
        free(core->packet);
        free(core->frame);
        free(core->request);
        free(core->reply);
        free(core);
        return NULL;
    }
    snprintf(core->device_id, sizeof(core->device_id), "%s", device_id);
    snprintf(core->name, sizeof(core->name), "%s", name);
    core->network = true;
    core->sequence = 1;
    core->retry_ms = RETRY_FIRST_MS;
    core->clock_offset = port->unix_ms(port->ctx) - (int64_t)port->now_ms(port->ctx);
    aka_sp_volume_start(&core->volume, port->volume(port->ctx));
    core->shown = aka_sp_volume_shown(&core->volume);
    return core;
}

void aka_sp_core_free(aka_sp_core_t *core)
{
    if (core == NULL) {
        return;
    }
    if (core->active && core->welcomed) {
        aka_sp_play_halt(core);
        core->active = false;
        aka_sp_play_notify(core, NULL, AKA_SP_FRAME_NOTIFY);
    }
    aka_sp_play_reset(core);
    disconnect(core);
    // The user's own level, now that nothing plays.
    core->port.set_volume(core->port.ctx, aka_sp_volume_user(&core->volume));
    free(core->packet);
    free(core->frame);
    free(core->request);
    free(core->reply);
    memset(core, 0, sizeof(*core));
    free(core);
}

void aka_sp_core_login(aka_sp_core_t *core, const aka_sp_creds_t *creds)
{
    if (creds->auth_len == 0) {
        return;
    }
    aka_sp_play_reset(core);
    disconnect(core);
    core->unsaved = false;
    core->creds = *creds;
    core->state = AKA_SP_CONNECTING;
    core->retry_at = aka_sp_core_now(core);
    core->retry_ms = RETRY_FIRST_MS;
    core->refusals = 0;
}

void aka_sp_core_resume(aka_sp_core_t *core, const aka_sp_creds_t *stored)
{
    core->kept = *stored;
    aka_sp_core_login(core, stored);
}

void aka_sp_core_forget(aka_sp_core_t *core)
{
    log_out(core, true);
}

void aka_sp_core_step(aka_sp_core_t *core, uint32_t wait_ms)
{
    if (core->state != AKA_SP_LOGGED_OUT && core->network) {
        if (core->connected) {
            receive(core, wait_ms);
        } else if ((int32_t)(aka_sp_core_now(core) - core->retry_at) >= 0) {
            connect(core);
        }
    }
    aka_sp_play_step(core);
    core->stale -= core->stale > 0 ? 1 : 0;
}

void aka_sp_core_network(aka_sp_core_t *core, bool up)
{
    if (up == core->network) {
        return;
    }
    core->network = up;
    if (!up) {
        disconnect(core);
        if (core->state == AKA_SP_ONLINE) {
            core->state = AKA_SP_CONNECTING;
        }
    }
    core->retry_at = aka_sp_core_now(core);
    core->retry_ms = RETRY_FIRST_MS;
}

aka_sp_state_t aka_sp_core_state(const aka_sp_core_t *core)
{
    return core->state;
}

bool aka_sp_core_playing(const aka_sp_core_t *core)
{
    return core->loaded && core->status == AKA_SP_STATUS_PLAY;
}

int aka_sp_core_user_volume(const aka_sp_core_t *core)
{
    return aka_sp_volume_user(&core->volume);
}
