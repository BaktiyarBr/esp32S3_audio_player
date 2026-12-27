// The `pm` console command.
#include <string.h>

#include "aka_console.h"
#include "aka_pm_board.h"

static esp_err_t cmd_pm(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "status") != 0) {
        return aka_console_fail("usage: pm status");
    }
    aka_pm_print_status();
    return ESP_OK;
}

AKA_CONSOLE_CMD(pm, "pm status: power state, CPU frequency and locks", cmd_pm);
