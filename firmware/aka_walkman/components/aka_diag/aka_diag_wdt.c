// The task watchdog over the audio feed, player and UI tasks. Their components
// know nothing of it: the linker sends one function of each task's loop through
// here (CMakeLists.txt), which counts as a sign of life. A task is only watched
// while it has work, so one that sleeps until it is woken does not trip it. A
// stall ends in a panic that names the task, and so in a core dump.
//
// Long work that is not a stall: a task that reads the card is alive (a slow
// seek, a large file, a big cover), and one that waits for the player is
// covered by the player's own watch.
#include <string.h>

#include "../aka_audio/aka_audio_priv.h"
#include "../aka_player/aka_player_port.h"
#include "../aka_player/aka_player_priv.h"
#include "aka_diag_priv.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "sdmmc_cmd.h"

#define TIMEOUT_MS (CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000)
// The player sleeps for at most some milliseconds while it has work.
#define PLAYER_LONG_SLEEP_MS 5000
#define ABORT_BYTES 40

typedef enum {
    WATCH_FEED,
    WATCH_PLAYER,
    WATCH_UI,
    WATCH_COUNT,
} watch_t;

static const char *TAG = "wdt";

// Each entry is written by its own task only; the watchdog interrupt reads them.
static struct {
    const char *name;
    TaskHandle_t task;
    volatile bool watched;
    volatile uint32_t beat_ms;
} watches[WATCH_COUNT] = {
    [WATCH_FEED] = {.name = "audio_feed"},
    [WATCH_PLAYER] = {.name = "player"},
    [WATCH_UI] = {.name = "ui"},
};

// A sign of life of the calling task, which is watched from now on.
static void beat(watch_t which)
{
    watches[which].beat_ms = (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount());
    if (!watches[which].watched) {
        watches[which].task = xTaskGetCurrentTaskHandle();
        watches[which].watched = esp_task_wdt_add(NULL) == ESP_OK;
    }
    if (watches[which].watched) {
        (void)esp_task_wdt_reset();
    }
}

static void unwatch(watch_t which)
{
    if (watches[which].watched) {
        watches[which].watched = false;
        (void)esp_task_wdt_delete(NULL);
    }
}

// The entry of the calling task if it is watched, else WATCH_COUNT.
static watch_t watched_caller(void)
{
    const TaskHandle_t caller = xTaskGetCurrentTaskHandle();
    for (watch_t i = 0; i < WATCH_COUNT; i++) {
        if (watches[i].watched && watches[i].task == caller) {
            return i;
        }
    }
    return WATCH_COUNT;
}

// ---- the audio feed: watched from the first block to the stop ----

bool __real_audio_feed_step(void);
bool __wrap_audio_feed_step(void);

bool __wrap_audio_feed_step(void)
{
    beat(WATCH_FEED);
    const bool more = __real_audio_feed_step();
    if (!more) {
        unwatch(WATCH_FEED); // it sleeps until the output starts again
    }
    return more;
}

// ---- the player: watched unless it waits for a command ----

uint32_t __real_aka_player_engine_step(uint32_t now_ms);
uint32_t __wrap_aka_player_engine_step(uint32_t now_ms);

uint32_t __wrap_aka_player_engine_step(uint32_t now_ms)
{
    beat(WATCH_PLAYER);
    const uint32_t sleep_ms = __real_aka_player_engine_step(now_ms);
    if (sleep_ms >= PLAYER_LONG_SLEEP_MS) {
        unwatch(WATCH_PLAYER);
    }
    return sleep_ms;
}

esp_err_t __real_aka_player_engine_handle(const aka_player_cmd_t *command);
esp_err_t __wrap_aka_player_engine_handle(const aka_player_cmd_t *command);

esp_err_t __wrap_aka_player_engine_handle(const aka_player_cmd_t *command)
{
    beat(WATCH_PLAYER);
    return __real_aka_player_engine_handle(command);
}

// ---- the UI: it wakes at least every second ----

// The argument is the UI's own state (aka_ui_t), which is only handed on.
uint32_t __real_aka_ui_core_wait_ms(const void *ui);
uint32_t __wrap_aka_ui_core_wait_ms(const void *ui);

uint32_t __wrap_aka_ui_core_wait_ms(const void *ui)
{
    beat(WATCH_UI);
    return __real_aka_ui_core_wait_ms(ui);
}

// ---- long work that is not a stall ----

esp_err_t __real_aka_player_port_call(const aka_player_cmd_t *command);
esp_err_t __wrap_aka_player_port_call(const aka_player_cmd_t *command);

esp_err_t __wrap_aka_player_port_call(const aka_player_cmd_t *command)
{
    const watch_t caller = watched_caller();
    if (caller == WATCH_COUNT) {
        return __real_aka_player_port_call(command);
    }
    unwatch(caller);
    const esp_err_t err = __real_aka_player_port_call(command);
    beat(caller);
    return err;
}

esp_err_t __real_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t start, size_t count);
esp_err_t __wrap_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t start, size_t count);

esp_err_t __wrap_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t start, size_t count)
{
    const esp_err_t err = __real_sdmmc_read_sectors(card, dst, start, count);
    const watch_t caller = watched_caller();
    if (caller != WATCH_COUNT && err == ESP_OK) {
        beat(caller);
    }
    return err;
}

// ---- the stall ----

// Called by the watchdog interrupt for any entry that is late, the idle tasks
// included: only the three tasks here lead to a restart.
void esp_task_wdt_isr_user_handler(void)
{
    aka_diag_beat_t beats[WATCH_COUNT];
    for (watch_t i = 0; i < WATCH_COUNT; i++) {
        beats[i] = (aka_diag_beat_t){
            .name = watches[i].name, .watched = watches[i].watched, .beat_ms = watches[i].beat_ms};
    }
    const uint32_t now = (uint32_t)pdTICKS_TO_MS(xTaskGetTickCountFromISR());
    const char *name = aka_diag_wdt_culprit(beats, WATCH_COUNT, now, TIMEOUT_MS);
    if (name == NULL) {
        return;
    }
    static char reason[ABORT_BYTES]; // the core dump keeps it
    strlcpy(reason, "wdt: task=", sizeof(reason));
    strlcat(reason, name, sizeof(reason));
    ESP_DRAM_LOGE(TAG, "task=%s", name);
    esp_system_abort(reason);
}
