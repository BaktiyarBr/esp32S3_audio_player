// The `mode` command. Plain C, tested on the host.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_mode_priv.h"

#define MODE_USAGE "usage: mode list|get|set <name>|test-cycle [n]"
#define CYCLES_MAX 100

static esp_err_t list(void)
{
    const char *on = aka_mode_current();
    for (const aka_mode_stack_t *stack = aka_mode_next(NULL); stack != NULL;
         stack = aka_mode_next(stack)) {
        const aka_mode_needs_t *needs = &stack->needs;
        printf("mode: name=%s active=%d wifi=%d usb_otg=%d ble_ok=%d psram_mb=%u "
               "internal_kb=%u\n",
               stack->name, strcmp(stack->name, on) == 0, needs->wifi, needs->usb_otg,
               needs->ble_ok, needs->psram_mb, needs->internal_kb);
    }
    return ESP_OK;
}

static esp_err_t finish(aka_mode_result_t result)
{
    return result == AKA_MODE_OK ? ESP_OK : aka_console_fail("%s", aka_mode_reason(result));
}

// local -> the dummy stack -> local, `cycles` times.
static esp_err_t test_cycle(long cycles)
{
    if (strcmp(aka_mode_current(), AKA_MODE_LOCAL) != 0) {
        return aka_console_fail("only from local");
    }
    aka_mode_stack_t *local = aka_mode_find(AKA_MODE_LOCAL);
    aka_mode_result_t result = AKA_MODE_OK;
    for (long i = 0; i < cycles && result == AKA_MODE_OK; i++) {
        result = aka_mode_switch(aka_mode_port_dummy(), false);
        if (result == AKA_MODE_OK) {
            result = aka_mode_switch(local, false);
        }
    }
    return finish(result);
}

static esp_err_t cmd_mode(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "list") == 0) {
        return list();
    }
    if (argc == 2 && strcmp(argv[1], "get") == 0) {
        printf("mode: %s\n", aka_mode_current());
        return ESP_OK;
    }
    if (argc == 3 && strcmp(argv[1], "set") == 0) {
        return finish(aka_mode_set(argv[2]));
    }
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "test-cycle") == 0) {
        char *end = NULL;
        const long cycles = argc == 3 ? strtol(argv[2], &end, 10) : 1;
        const bool number = argc == 2 || (end != argv[2] && *end == '\0');
        if (number && cycles >= 1 && cycles <= CYCLES_MAX) {
            return test_cycle(cycles);
        }
    }
    return aka_console_fail(MODE_USAGE);
}

AKA_CONSOLE_CMD(mode, "list, show or switch the runtime mode", cmd_mode);
