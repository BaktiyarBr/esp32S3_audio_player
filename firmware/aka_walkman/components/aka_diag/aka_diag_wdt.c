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
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_private/crosscore_int.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/freertos_debug.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "sdmmc_cmd.h"
#include "xtensa_context.h"

#define TIMEOUT_MS (CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000)
#define LONG_TIMEOUT_MS 60000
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

// ---- one long wait ----

void aka_diag_wdt_allow_long(bool on)
{
    // As the watchdog is set up at boot, but for the time.
    esp_task_wdt_config_t config = {.timeout_ms = on ? LONG_TIMEOUT_MS : TIMEOUT_MS};
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    config.idle_core_mask |= 1u << 0;
#endif
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
    config.idle_core_mask |= 1u << 1;
#endif
#if CONFIG_ESP_TASK_WDT_PANIC
    config.trigger_panic = true;
#endif
    const esp_err_t err = esp_task_wdt_reconfigure(&config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "reconfigure rc=%s", esp_err_to_name(err));
    }
}

// ---- the stall ----

// The return addresses of a task that is not running on the other core, from
// the frame its context was saved in. Returns how many.
static uint32_t backtrace_of(TaskHandle_t task, uint32_t *out, uint32_t max)
{
    TaskSnapshot_t snapshot = {0};
    if (vTaskGetSnapshot(task, &snapshot) != pdTRUE) {
        return 0;
    }
    const uint32_t saved = (uint32_t)snapshot.pxTopOfStack;
    if (!esp_stack_ptr_is_sane(saved)) {
        return 0;
    }
    const XtExcFrame *interrupted = (const XtExcFrame *)saved;
    esp_backtrace_frame_t frame;
    if (interrupted->exit != 0) {
        frame = (esp_backtrace_frame_t){
            .pc = interrupted->pc, .sp = interrupted->a1, .next_pc = interrupted->a0};
    } else {
        // It gave up the core by itself. The registers of the function that
        // did were spilled just below the saved frame.
        const uint32_t *below = (const uint32_t *)saved;
        frame = (esp_backtrace_frame_t){.pc = ((const XtSolFrame *)saved)->pc,
                                        .sp = below[-3],
                                        .next_pc = below[-4]};
    }
    uint32_t depth = 0;
    out[depth++] = esp_cpu_process_stack_pc(frame.pc);
    while (depth < max && frame.next_pc != 0 && esp_stack_ptr_is_sane(frame.sp)) {
        const bool sane = esp_backtrace_get_next_frame(&frame);
        out[depth++] = esp_cpu_process_stack_pc(frame.pc);
        if (!sane) {
            break;
        }
    }
    return depth;
}

// Notes the task in RTC memory and restarts with a core dump.
static void __attribute__((noreturn)) stop_for(watch_t which)
{
    ESP_DRAM_LOGE(TAG, "task=%s", watches[which].name);
    const int other = !xPortGetCoreID();
    const bool on_other = xTaskGetCurrentTaskHandleForCore(other) == watches[which].task;
    aka_diag_stall_t *stall = aka_diag_coredump_stall();
    strlcpy(stall->task, watches[which].name, sizeof(stall->task));
    stall->in_dump = on_other;
    stall->depth = 0;
    if (on_other) {
        // Its registers are in that core only: it has to crash there.
        esp_crosscore_int_send_twdt_abort(other);
        for (;;) {
        }
    }
    stall->depth = backtrace_of(watches[which].task, stall->backtrace, AKA_DIAG_BT_MAX);
    static char reason[ABORT_BYTES]; // the core dump keeps it
    strlcpy(reason, "wdt: task=", sizeof(reason));
    strlcat(reason, watches[which].name, sizeof(reason));
    esp_system_abort(reason);
}

static bool is_running(TaskHandle_t task)
{
    return task == xTaskGetCurrentTaskHandleForCore(0) ||
           task == xTaskGetCurrentTaskHandleForCore(1);
}

// Called by the watchdog interrupt for any entry that is late, the idle tasks
// included: only the three tasks here lead to a restart.
void esp_task_wdt_isr_user_handler(void)
{
    aka_diag_beat_t beats[WATCH_COUNT];
    for (watch_t i = 0; i < WATCH_COUNT; i++) {
        beats[i] = (aka_diag_beat_t){.name = watches[i].name,
                                     .watched = watches[i].watched,
                                     .running = watches[i].watched && is_running(watches[i].task),
                                     .beat_ms = watches[i].beat_ms};
    }
    const uint32_t now = (uint32_t)pdTICKS_TO_MS(xTaskGetTickCountFromISR());
    const char *name = aka_diag_wdt_culprit(beats, WATCH_COUNT, now, TIMEOUT_MS);
    for (watch_t i = 0; name != NULL && i < WATCH_COUNT; i++) {
        if (watches[i].name == name) {
            stop_for(i);
        }
    }
}
