// The `tags` console command.
#include <stdio.h>

#include "aka_console.h"
#include "aka_tags_report.h"

static esp_err_t cmd_tags(int argc, char **argv)
{
    if (argc != 2) {
        return aka_console_fail("usage: tags <path>");
    }
    const esp_err_t err = aka_tags_report(argv[1], stdout);
    switch (err) {
    case ESP_OK: return ESP_OK;
    case ESP_ERR_NOT_FOUND: return aka_console_fail("not found");
    case ESP_ERR_NO_MEM: return aka_console_fail("no memory");
    default: return aka_console_fail("read failed");
    }
}

AKA_CONSOLE_CMD(tags, "tags <path>: print the tags and the cover checksum", cmd_tags);
