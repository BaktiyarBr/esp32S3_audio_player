// See spk_hooks.h.
#include "spk_hooks.h"

#include <string.h>

#include "aka_player_report.h" // TEMPORARY, see spk_hooks.h
#include "aka_session.h"
#include "aka_spoken.h"
#include "esp_log.h"
#include "spk_engine.h"
#include "spk_port.h"

#define TAG "spoken"
#define LOCAL_SOURCE "local"

static spk_keys_t keys; // behind SPK_LOCK_TOLD

static uint32_t now_ms(void)
{
    return (uint32_t)(spk_port_now_us() / 1000);
}

// ---------------- the player's track changes ----------------

void __real_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec);
void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec);

// Runs in the player task.
void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec)
{
    __real_aka_player_report_describe(info, entry, given, hint, codec);
    if (given == NULL) {
        spk_engine_told(entry->path, entry->start_ms, entry->end_ms);
    } else {
        spk_engine_told("", 0, 0); // a stream: no file
    }
}

// ---------------- the keys ----------------

esp_err_t __real_aka_session_cmd(aka_session_cmd_t cmd, int32_t value);
esp_err_t __wrap_aka_session_cmd(aka_session_cmd_t cmd, int32_t value);

// Runs in the task that sends the command.
esp_err_t __wrap_aka_session_cmd(aka_session_cmd_t cmd, int32_t value)
{
    aka_session_info_t info;
    const bool step = cmd == AKA_SESSION_CMD_NEXT || cmd == AKA_SESSION_CMD_PREV;
    if (!step || !aka_spoken_active() || aka_session_info(&info) != ESP_OK
        || strcmp(info.source, LOCAL_SOURCE) != 0) {
        return __real_aka_session_cmd(cmd, value);
    }
    spk_do_t act;
    spk_port_lock(SPK_LOCK_TOLD);
    keys = spk_keys_command(keys, cmd == AKA_SESSION_CMD_NEXT, now_ms(), &act);
    spk_port_unlock(SPK_LOCK_TOLD);
    if (act != SPK_DO_NOTHING) {
        spk_port_do(act);
    }
    return ESP_OK;
}

void spk_hooks_key(const aka_event_key_t *event)
{
    spk_do_t act;
    spk_port_lock(SPK_LOCK_TOLD);
    keys = spk_keys_event(keys, event, now_ms(), &act);
    spk_port_unlock(SPK_LOCK_TOLD);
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
