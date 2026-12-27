// The `lyrics` console command. Plain C, tested on the host.
#include <stdio.h>

#include "aka_console.h"
#include "aka_lyrics_priv.h"

#define WAIT_STEP_MS 20
#define WAIT_MAX_MS 5000
#define REPORT_BYTES (AKA_LYRICS_LINE_BYTES + 128)

static esp_err_t cmd_lyrics(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: lyrics");
    }
    // What plays may have changed a moment ago: the task looks first.
    const unsigned ticket = aka_lyrics_request();
    for (int waited = 0; !aka_lyrics_served(ticket); waited += WAIT_STEP_MS) {
        if (waited >= WAIT_MAX_MS) {
            return aka_console_fail("still loading");
        }
        aka_lyrics_port_sleep(WAIT_STEP_MS);
    }
    static char report[REPORT_BYTES]; // of the console task
    aka_lyrics_report(report, sizeof(report));
    fputs(report, stdout);
    return ESP_OK;
}

AKA_CONSOLE_CMD(lyrics, "lyrics: source, lines and the current line", cmd_lyrics);
