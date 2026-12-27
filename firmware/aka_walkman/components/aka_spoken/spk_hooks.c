// See spk_hooks.h.
#include "spk_hooks.h"

#include <string.h>

#include "aka_player_track.h" // TEMPORARY, see spk_hooks.h
#include "aka_session.h"
#include "aka_spoken.h"
#include "esp_log.h"
#include "spk_engine.h"
#include "spk_port.h"

#define TAG "spoken"
#define LOCAL_SOURCE "local"

static spk_keys_t keys; // behind SPK_LOCK_KEYS

static uint32_t now_ms(void)
{
    return (uint32_t)(spk_port_now_us() / 1000);
}

// ---------------- the player's track changes ----------------

// The player asks for the length of the track that is heard, when it announces
// it and often after that; the first time with a new number is the change.
__typeof__(aka_player_track_duration_ms) __real_aka_player_track_duration_ms;
__typeof__(aka_player_track_duration_ms) __wrap_aka_player_track_duration_ms;

// Runs in the player task.
uint32_t __wrap_aka_player_track_duration_ms(const aka_player_track_t *track)
{
    static uint32_t noted; // the player task's
    if (track->serial != noted) {
        noted = track->serial;
        spk_engine_told(track->path); // "" for a stream: no file
    }
    return __real_aka_player_track_duration_ms(track);
}

// ---------------- the keys ----------------

esp_err_t __real_aka_session_cmd(aka_session_cmd_t cmd, int32_t value);
esp_err_t __wrap_aka_session_cmd(aka_session_cmd_t cmd, int32_t value);

// Whether the player is what the command goes to. Apart, so that only a command
// that needs to know pays for the information on the stack of its task.
static __attribute__((noinline)) bool local_active(void)
{
    aka_session_info_t info;
    return aka_session_info(&info) == ESP_OK && strcmp(info.source, LOCAL_SOURCE) == 0;
}

// Runs in the task that sends the command.
esp_err_t __wrap_aka_session_cmd(aka_session_cmd_t cmd, int32_t value)
{
    const bool step = cmd == AKA_SESSION_CMD_NEXT || cmd == AKA_SESSION_CMD_PREV;
    if (!step || !aka_spoken_active() || !local_active()) {
        return __real_aka_session_cmd(cmd, value);
    }
    spk_do_t act;
    spk_port_lock(SPK_LOCK_KEYS);
    keys = spk_keys_command(keys, cmd == AKA_SESSION_CMD_NEXT, now_ms(), &act);
    spk_port_unlock(SPK_LOCK_KEYS);
    if (act != SPK_DO_NOTHING) {
        spk_port_do(act);
    }
    return ESP_OK;
}

void spk_hooks_key(const aka_event_key_t *event)
{
    spk_do_t act;
    spk_port_lock(SPK_LOCK_KEYS);
    keys = spk_keys_event(keys, event, now_ms(), &act);
    spk_port_unlock(SPK_LOCK_KEYS);
    if (act != SPK_DO_NOTHING) {
        spk_port_do(act);
    }
}

void spk_hooks_act(spk_do_t act)
{
    esp_err_t err = ESP_OK;
    switch (act) {
    case SPK_DO_BACK: err = aka_spoken_skip(-AKA_SPOKEN_SKIP_BACK_S); break;
    case SPK_DO_FORWARD: err = aka_spoken_skip(AKA_SPOKEN_SKIP_FORWARD_S); break;
    case SPK_DO_CHAPTER_PREV: err = aka_spoken_chapter_step(-1); break;
    case SPK_DO_CHAPTER_NEXT: err = aka_spoken_chapter_step(1); break;
    default: break;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "key rc=%s", esp_err_to_name(err));
    }
}

void spk_hooks_reset(void)
{
    keys = (spk_keys_t){0};
}
