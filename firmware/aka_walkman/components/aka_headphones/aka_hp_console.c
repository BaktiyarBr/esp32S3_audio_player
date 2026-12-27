// The `hp` and `profile` console commands.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_hp_task.h"

#define HP_USAGE "usage: hp status|measure"
#define PROFILE_USAGE "usage: profile list | use <name> | off | import [<path>]"
#define WHY_BYTES 64

static esp_err_t run(aka_hp_cmd_t cmd, const char *arg)
{
    char why[WHY_BYTES];
    const esp_err_t err = aka_hp_task_call(cmd, arg, why, sizeof(why));
    if (err == ESP_OK) {
        return ESP_OK;
    }
    return aka_console_fail("%s", why[0] != '\0' ? why : esp_err_to_name(err));
}

static esp_err_t cmd_hp(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "status") == 0) {
        return run(AKA_HP_CMD_STATUS, NULL);
    }
    if (argc == 2 && strcmp(argv[1], "measure") == 0) {
        return run(AKA_HP_CMD_MEASURE, NULL);
    }
    return aka_console_fail(HP_USAGE);
}

// A name with spaces may be typed without quotes.
static bool joined(int argc, char **argv, char *out, size_t size)
{
    size_t used = 0;
    for (int i = 2; i < argc; i++) {
        const int length =
            snprintf(out + used, size - used, "%s%s", i > 2 ? " " : "", argv[i]);
        if (length < 0 || (size_t)length >= size - used) {
            return false;
        }
        used += (size_t)length;
    }
    return used > 0;
}

static esp_err_t cmd_profile(int argc, char **argv)
{
    const char *verb = argc >= 2 ? argv[1] : "";
    if (argc == 2 && strcmp(verb, "list") == 0) {
        return run(AKA_HP_CMD_LIST, NULL);
    }
    if (argc == 2 && strcmp(verb, "off") == 0) {
        return run(AKA_HP_CMD_OFF, NULL);
    }
    if (argc == 2 && strcmp(verb, "import") == 0) {
        return run(AKA_HP_CMD_IMPORT_ALL, NULL);
    }
    static char arg[AKA_HP_ARG_BYTES]; // the console task only
    if (strcmp(verb, "use") == 0 && joined(argc, argv, arg, sizeof(arg))) {
        return run(AKA_HP_CMD_USE, arg);
    }
    if (strcmp(verb, "import") == 0 && joined(argc, argv, arg, sizeof(arg))) {
        return run(AKA_HP_CMD_IMPORT, arg);
    }
    return aka_console_fail(PROFILE_USAGE);
}

AKA_CONSOLE_CMD(hp, "hp status|measure: the headphones and the gain", cmd_hp);
AKA_CONSOLE_CMD(profile, "profile list|use <name>|off|import [<path>]: headphone EQ profiles",
                cmd_profile);
