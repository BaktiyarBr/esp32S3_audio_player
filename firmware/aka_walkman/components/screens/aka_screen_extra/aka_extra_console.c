// `ui progress`, `ui error` and `ui event`. The `ui` command belongs to aka_ui
// and has no way to add to it, so this component registers its own `ui` in
// front of it and hands every other line on. Plain C, tested on the host.
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_extra_priv.h"

// Constructors with a priority run before those without one, so this command is
// registered first. The console finds the first of two equal names, and lists
// them in the order they came.
#define BEFORE_OTHER_COMMANDS 101

#define PROGRESS_USAGE "usage: ui progress <0-100> <text>"
#define ERROR_USAGE "usage: ui error <code>"
#define EVENT_USAGE                                                             \
    "usage: ui event batt_low|batt_critical|charging|discharging|sd_removed|" \
    "sd_mounted|dac_fault"

static esp_err_t cmd_ui_extra(int argc, char **argv);

static aka_console_cmd_t command = {
    .name = "ui",
    .help = "also: progress <0-100> <text>, error <code>, event <name>",
    .fn = cmd_ui_extra,
};

__attribute__((constructor(BEFORE_OTHER_COMMANDS))) static void register_command(void)
{
    aka_console_register(&command);
}

bool aka_extra_console_chained(void)
{
    return command.next != NULL && strcmp(command.next->name, command.name) == 0;
}

static esp_err_t result(esp_err_t err)
{
    return err == ESP_OK ? ESP_OK : aka_console_fail("ui not running: %s", esp_err_to_name(err));
}

static esp_err_t run_progress(int argc, char **argv)
{
    if (argc != 4) {
        return aka_console_fail(PROGRESS_USAGE);
    }
    char *end = NULL;
    errno = 0;
    const long percent = strtol(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || errno != 0 || percent < 0 || percent > 100) {
        return aka_console_fail("percent must be 0..100");
    }
    return result(aka_ui_progress((int)percent, argv[3]));
}

static esp_err_t run_error(int argc, char **argv)
{
    if (argc != 3 || argv[2][0] == '\0') {
        return aka_console_fail(ERROR_USAGE);
    }
    return result(aka_ui_error(argv[2]));
}

static esp_err_t run_event(int argc, char **argv)
{
    if (argc != 3 || !aka_extra_inject(argv[2])) {
        return aka_console_fail(EVENT_USAGE);
    }
    return ESP_OK;
}

static esp_err_t cmd_ui_extra(int argc, char **argv)
{
    // What is asked for now must not wait behind the boot splash.
    aka_extra_splash_end();
    if (argc > 1) {
        if (strcmp(argv[1], "progress") == 0) {
            return run_progress(argc, argv);
        }
        if (strcmp(argv[1], "error") == 0) {
            return run_error(argc, argv);
        }
        if (strcmp(argv[1], "event") == 0) {
            return run_event(argc, argv);
        }
    }
    if (!aka_extra_console_chained()) {
        return aka_console_fail("ui not available");
    }
    return command.next->fn(argc, argv);
}
