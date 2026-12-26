// The `input` console command. Plain C, tested on the host.
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_input_priv.h"

#define USAGE "usage: input log on|off, input inject <key> <evt> [val]"

static esp_err_t send(aka_input_msg_t msg)
{
    const esp_err_t err = aka_input_send(&msg);
    return err == ESP_OK ? ESP_OK : aka_console_fail("input not running: %s", esp_err_to_name(err));
}

static esp_err_t run_log(const char *state)
{
    const bool on = strcmp(state, "on") == 0;
    if (!on && strcmp(state, "off") != 0) {
        return aka_console_fail(USAGE);
    }
    return send((aka_input_msg_t){.type = AKA_INPUT_MSG_LOG, .value = on});
}

static int find_key(const char *name)
{
    for (int key = 0; key < AKA_KEY_COUNT; key++) {
        if (strcmp(AKA_KEY_MAP[key].name, name) == 0) {
            return key;
        }
    }
    return -1;
}

static int find_action(const char *name)
{
    for (int action = 0; action < AKA_INPUT_ACTION_COUNT; action++) {
        if (strcmp(AKA_INPUT_ACTION_NAMES[action], name) == 0) {
            return action;
        }
    }
    return -1;
}

// The encoder turns, pushes and is held; the keys do everything else.
static bool can_send(aka_key_id_t key, aka_key_action_t action)
{
    if (key == AKA_KEY_ENC) {
        return action == AKA_KEY_ROTATE || action == AKA_KEY_PUSH || action == AKA_KEY_LONG;
    }
    return action != AKA_KEY_ROTATE && action != AKA_KEY_PUSH;
}

// A signed step count other than 0.
static bool parse_steps(const char *text, int16_t *steps)
{
    char *end = NULL;
    errno = 0;
    const long number = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || number == 0 || number < INT16_MIN ||
        number > INT16_MAX) {
        return false;
    }
    *steps = (int16_t)number;
    return true;
}

// argv: <key> <evt>, and the step count after rot.
static esp_err_t run_inject(int argc, char **argv)
{
    const int key = find_key(argv[0]);
    if (key < 0) {
        return aka_console_fail("key must be mx1|mx2|mx3|mx4|src|enc");
    }
    const int action = find_action(argv[1]);
    if (action < 0) {
        return aka_console_fail("evt must be press|release|push|long|double|repeat|rot");
    }
    if (!can_send((aka_key_id_t)key, (aka_key_action_t)action)) {
        return aka_console_fail("%s has no %s event", argv[0], argv[1]);
    }
    int16_t steps = 0;
    if (action == AKA_KEY_ROTATE) {
        if (argc != 3 || !parse_steps(argv[2], &steps)) {
            return aka_console_fail("usage: input inject enc rot <steps, not 0>");
        }
    } else if (argc != 2) {
        return aka_console_fail(USAGE);
    }
    return send((aka_input_msg_t){
        .type = AKA_INPUT_MSG_INJECT,
        .inject = {.key = (aka_key_id_t)key, .action = (aka_key_action_t)action, .value = steps},
    });
}

static esp_err_t cmd_input(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "log") == 0) {
        return run_log(argv[2]);
    }
    if ((argc == 4 || argc == 5) && strcmp(argv[1], "inject") == 0) {
        return run_inject(argc - 2, argv + 2);
    }
    return aka_console_fail(USAGE);
}

AKA_CONSOLE_CMD(input, "keys and knob: log on|off, inject <key> <evt> [val]", cmd_input);
