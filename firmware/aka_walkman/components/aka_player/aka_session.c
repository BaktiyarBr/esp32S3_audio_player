// The registry of now-playing sessions. Slot 0 is the local player. Plain C,
// tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_player.h"
#include "aka_player_port.h"
#include "aka_session.h"

#define LOCAL 0

struct aka_session {
    bool used;
    aka_session_ops_t ops;
    aka_session_info_t info;
};

static esp_err_t local_play_pause(void *ctx)
{
    (void)ctx;
    return aka_player_toggle();
}

static esp_err_t local_next(void *ctx)
{
    (void)ctx;
    return aka_player_next();
}

static esp_err_t local_prev(void *ctx)
{
    (void)ctx;
    return aka_player_prev();
}

static esp_err_t local_seek(void *ctx, uint32_t ms)
{
    (void)ctx;
    return aka_player_seek(ms);
}

// Behind AKA_PLAYER_LOCK_SESSION.
static aka_player_volume_fn volume_fn;
static void *volume_ctx;

// Volume is not the player's: whoever has it registers a handler (ticket 019).
static esp_err_t local_set_volume(void *ctx, int percent)
{
    (void)ctx;
    aka_player_port_lock(AKA_PLAYER_LOCK_SESSION);
    const aka_player_volume_fn fn = volume_fn;
    void *const fn_ctx = volume_ctx;
    aka_player_port_unlock(AKA_PLAYER_LOCK_SESSION);
    return fn != NULL ? fn(fn_ctx, percent) : ESP_ERR_NOT_SUPPORTED;
}

// Behind AKA_PLAYER_LOCK_SESSION.
static aka_session_t sessions[AKA_SESSION_MAX] = {
    [LOCAL] = {.used = true,
               .ops = {.play_pause = local_play_pause,
                       .next = local_next,
                       .prev = local_prev,
                       .seek = local_seek,
                       .set_volume = local_set_volume},
               .info = {.source = AKA_PLAYER_LOCAL_SOURCE}},
};
static size_t active = LOCAL;

static void lock(void)
{
    aka_player_port_lock(AKA_PLAYER_LOCK_SESSION);
}

static void unlock(void)
{
    aka_player_port_unlock(AKA_PLAYER_LOCK_SESSION);
}

void aka_player_set_volume_handler(aka_player_volume_fn fn, void *ctx)
{
    lock();
    volume_fn = fn;
    volume_ctx = ctx;
    unlock();
}

static bool is_registered(const aka_session_t *session)
{
    for (size_t i = 0; i < AKA_SESSION_MAX; i++) {
        if (session == &sessions[i]) {
            return sessions[i].used;
        }
    }
    return false;
}

static void announce(const char *source)
{
    aka_event_session_t payload = {0};
    snprintf(payload.source, sizeof(payload.source), "%s", source);
    aka_player_port_post(AKA_EVENT_SESSION_CHANGED, &payload, sizeof(payload));
}

esp_err_t aka_session_register(const char *source, const aka_session_ops_t *ops,
                               aka_session_t **out)
{
    if (source == NULL || source[0] == '\0' || ops == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_ERR_NO_MEM;
    lock();
    for (size_t i = 0; i < AKA_SESSION_MAX; i++) {
        if (!sessions[i].used) {
            sessions[i] = (aka_session_t){.used = true, .ops = *ops};
            snprintf(sessions[i].info.source, sizeof(sessions[i].info.source), "%s", source);
            *out = &sessions[i];
            err = ESP_OK;
            break;
        }
    }
    unlock();
    return err;
}

void aka_session_unregister(aka_session_t *session)
{
    char source[AKA_EVENT_NAME_LEN] = "";
    lock();
    const bool removable = is_registered(session) && session != &sessions[LOCAL];
    if (removable) {
        if (session == &sessions[active]) {
            active = LOCAL;
            snprintf(source, sizeof(source), "%s", sessions[LOCAL].info.source);
        }
        *session = (aka_session_t){0};
    }
    unlock();
    if (source[0] != '\0') {
        announce(source);
    }
}

// Lock held.
static void store(aka_session_t *session, const aka_session_info_t *info)
{
    char source[AKA_EVENT_NAME_LEN];
    snprintf(source, sizeof(source), "%s", session->info.source);
    session->info = *info;
    if (session->info.source[0] == '\0') {
        snprintf(session->info.source, sizeof(session->info.source), "%s", source);
    }
}

esp_err_t aka_session_publish(aka_session_t *session, const aka_session_info_t *info)
{
    if (info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    const bool known = is_registered(session);
    if (known) {
        store(session, info);
    }
    unlock();
    return known ? ESP_OK : ESP_ERR_INVALID_ARG;
}

void aka_player_session_publish_local(const aka_session_info_t *info)
{
    lock();
    store(&sessions[LOCAL], info);
    unlock();
}

esp_err_t aka_session_activate(aka_session_t *session)
{
    char source[AKA_EVENT_NAME_LEN] = "";
    lock();
    aka_session_t *next = session != NULL ? session : &sessions[LOCAL];
    const bool known = is_registered(next);
    if (known && next != &sessions[active]) {
        active = (size_t)(next - sessions);
        snprintf(source, sizeof(source), "%s", next->info.source);
    }
    unlock();
    if (source[0] != '\0') {
        announce(source);
    }
    return known ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t aka_session_info(aka_session_info_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    *out = sessions[active].info;
    unlock();
    return ESP_OK;
}

// Runs outside the lock: the source may publish from it.
static esp_err_t run(const aka_session_ops_t *ops, aka_session_cmd_t cmd, int32_t value)
{
    switch (cmd) {
    case AKA_SESSION_CMD_PLAY_PAUSE:
        return ops->play_pause != NULL ? ops->play_pause(ops->ctx) : ESP_ERR_NOT_SUPPORTED;
    case AKA_SESSION_CMD_NEXT:
        return ops->next != NULL ? ops->next(ops->ctx) : ESP_ERR_NOT_SUPPORTED;
    case AKA_SESSION_CMD_PREV:
        return ops->prev != NULL ? ops->prev(ops->ctx) : ESP_ERR_NOT_SUPPORTED;
    case AKA_SESSION_CMD_SEEK:
        if (value < 0) {
            return ESP_ERR_INVALID_ARG;
        }
        return ops->seek != NULL ? ops->seek(ops->ctx, (uint32_t)value) : ESP_ERR_NOT_SUPPORTED;
    case AKA_SESSION_CMD_VOLUME:
        return ops->set_volume != NULL ? ops->set_volume(ops->ctx, value) : ESP_ERR_NOT_SUPPORTED;
    default: return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t aka_session_cmd(aka_session_cmd_t cmd, int32_t value)
{
    lock();
    const aka_session_ops_t ops = sessions[active].ops;
    unlock();
    return run(&ops, cmd, value);
}

void aka_player_session_reset(void)
{
    lock();
    for (size_t i = LOCAL + 1; i < AKA_SESSION_MAX; i++) {
        sessions[i] = (aka_session_t){0};
    }
    active = LOCAL;
    sessions[LOCAL].info = (aka_session_info_t){.source = AKA_PLAYER_LOCAL_SOURCE};
    unlock();
}
