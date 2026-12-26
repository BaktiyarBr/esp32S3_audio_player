// The `ui` console command. Each one returns once the result is on the screen,
// so `lcd dump` right after it shows it. Plain C, tested on the host.
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_ui_priv.h"
#include "key_map.h"

#define USAGE "usage: ui show <name> | back | key <name> <evt> [val] | toast <text>"
#define KEY_USAGE "usage: ui key <mx1|mx2|mx3|mx4|src|enc> <evt> [val]"

// As `input inject` names them.
static const char *const ACTIONS[] = {
    [AKA_KEY_PRESS] = "press",   [AKA_KEY_RELEASE] = "release", [AKA_KEY_PUSH] = "push",
    [AKA_KEY_LONG] = "long",     [AKA_KEY_DOUBLE] = "double",   [AKA_KEY_REPEAT] = "repeat",
    [AKA_KEY_ROTATE] = "rot",
};

static esp_err_t run(const aka_ui_msg_t *msg)
{
    const esp_err_t err = aka_ui_send_and_wait(msg);
    return err == ESP_OK ? ESP_OK : aka_console_fail("ui not running: %s", esp_err_to_name(err));
}

static esp_err_t run_show(const char *name)
{
    const aka_screen_t *screen = aka_screen_find(name);
    if (screen == NULL) {
        return aka_console_fail("no screen %s", name);
    }
    return run(&(aka_ui_msg_t){.type = AKA_UI_MSG_SHOW, .screen = screen});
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
    for (size_t action = 0; action < sizeof(ACTIONS) / sizeof(ACTIONS[0]); action++) {
        if (strcmp(ACTIONS[action], name) == 0) {
            return (int)action;
        }
    }
    return -1;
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

// argv: <name> <evt>, and the step count after rot.
static esp_err_t run_key(int argc, char **argv)
{
    const int key = find_key(argv[0]);
    const int action = find_action(argv[1]);
    if (key < 0 || action < 0) {
        return aka_console_fail(KEY_USAGE);
    }
    int16_t steps = 0;
    if (action == AKA_KEY_ROTATE) {
        if (key != AKA_KEY_ENC || argc != 3 || !parse_steps(argv[2], &steps)) {
            return aka_console_fail("usage: ui key enc rot <steps, not 0>");
        }
    } else if (argc != 2) {
        return aka_console_fail(KEY_USAGE);
    }
    return run(&(aka_ui_msg_t){
        .type = AKA_UI_MSG_KEY,
        .key = {.key = (aka_key_id_t)key, .action = (aka_key_action_t)action, .value = steps},
    });
}

static esp_err_t run_toast(const char *text)
{
    aka_ui_msg_t msg = {.type = AKA_UI_MSG_TOAST};
    aka_ui_copy_text(msg.text, sizeof(msg.text), text);
    return run(&msg);
}

static esp_err_t cmd_ui(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "show") == 0) {
        return run_show(argv[2]);
    }
    if (argc == 2 && strcmp(argv[1], "back") == 0) {
        return run(&(aka_ui_msg_t){.type = AKA_UI_MSG_POP});
    }
    if ((argc == 4 || argc == 5) && strcmp(argv[1], "key") == 0) {
        return run_key(argc - 2, argv + 2);
    }
    if (argc == 3 && strcmp(argv[1], "toast") == 0) {
        return run_toast(argv[2]);
    }
    return aka_console_fail(USAGE);
}

AKA_CONSOLE_CMD(ui, "screens: show <name>, back, key <name> <evt> [val], toast <text>",
                cmd_ui);
