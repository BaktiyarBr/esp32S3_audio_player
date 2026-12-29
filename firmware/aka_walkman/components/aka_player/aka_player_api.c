// The public calls, as commands to the player task. Plain C, tested on the
// host.
#include "aka_player_port.h"

static esp_err_t call(aka_player_op_t op)
{
    const aka_player_cmd_t command = {.op = op};
    return aka_player_port_call(&command);
}

esp_err_t aka_player_play(const char *path)
{
    if (path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const aka_player_cmd_t command = {.op = AKA_PLAYER_OP_PLAY, .path = path};
    return aka_player_port_call(&command);
}

esp_err_t aka_player_play_queue(void)
{
    return call(AKA_PLAYER_OP_PLAY_QUEUE);
}

esp_err_t aka_player_play_src(aka_src_t *src, const char *hint, const aka_session_info_t *info)
{
    if (src == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const aka_player_cmd_t command = {
        .op = AKA_PLAYER_OP_PLAY_SRC, .src = src, .hint = hint, .info = info};
    return aka_player_port_call(&command);
}

esp_err_t aka_player_pause(void)
{
    return call(AKA_PLAYER_OP_PAUSE);
}

esp_err_t aka_player_resume(void)
{
    return call(AKA_PLAYER_OP_RESUME);
}

esp_err_t aka_player_toggle(void)
{
    return call(AKA_PLAYER_OP_TOGGLE);
}

esp_err_t aka_player_stop(void)
{
    return call(AKA_PLAYER_OP_STOP);
}

esp_err_t aka_player_next(void)
{
    return call(AKA_PLAYER_OP_NEXT);
}

esp_err_t aka_player_prev(void)
{
    return call(AKA_PLAYER_OP_PREV);
}

esp_err_t aka_player_seek(uint32_t ms)
{
    const aka_player_cmd_t command = {.op = AKA_PLAYER_OP_SEEK, .ms = ms};
    return aka_player_port_call(&command);
}

esp_err_t aka_player_current_path(char *path, size_t size)
{
    if (path == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const aka_player_cmd_t command = {
        .op = AKA_PLAYER_OP_CURRENT_PATH, .path_out = path, .path_out_size = size};
    return aka_player_port_call(&command);
}

esp_err_t aka_player_set_gapless(bool on)
{
    const aka_player_cmd_t command = {.op = AKA_PLAYER_OP_GAPLESS, .on = on};
    return aka_player_port_call(&command);
}

esp_err_t aka_player_set_transform(aka_player_transform_fn fn, void *ctx)
{
    const aka_player_cmd_t command = {
        .op = AKA_PLAYER_OP_TRANSFORM, .transform = fn, .transform_ctx = ctx};
    return aka_player_port_call(&command);
}
