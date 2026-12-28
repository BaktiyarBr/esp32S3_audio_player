// The `dsd` console command. It returns once the file plays; the playing goes on
// in its own task.
#include "aka_codec.h"
#include "aka_console.h"
#include "aka_dsd_priv.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Where the engine's own jobs run: the audio core, below the feed task.
#define PLAY_CORE 1
#define PLAY_PRIORITY 5
#define PLAY_STACK_BYTES 8192

static void play_task(void *arg)
{
    (void)arg;
    aka_dsd_play_run();
    vTaskDelete(NULL);
}

static esp_err_t fail(esp_err_t err, const char *why)
{
    if (why != NULL) {
        return aka_console_fail("%s", why);
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return aka_console_fail("DAC is off");
    }
    return aka_console_fail("%s", aka_codec_err_name(err));
}

static esp_err_t cmd_dsd(int argc, char **argv)
{
    if (argc != 2) {
        return aka_console_fail("usage: dsd <path>");
    }
    const char *why = NULL;
    esp_err_t err = aka_dsd_play_begin(argv[1], &why);
    if (err != ESP_OK) {
        return fail(err, why);
    }
    if (xTaskCreatePinnedToCore(play_task, "dsd_play", PLAY_STACK_BYTES, NULL, PLAY_PRIORITY, NULL,
                                PLAY_CORE)
        != pdPASS) {
        aka_dsd_play_cancel();
        return aka_console_fail("no memory");
    }
    return ESP_OK;
}

AKA_CONSOLE_CMD(dsd, "dsd <path>: play a DSF or DFF file (DSD64 or DSD128)", cmd_dsd);
