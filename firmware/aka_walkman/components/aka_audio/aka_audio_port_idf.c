// ESP-IDF version of the port layer: tasks, locks, memory, power locks, the DAC
// driver. I2S is in aka_audio_port_i2s.c.
// The driver has no getters for volume, gain and DoP, and init resets all three.
// Its state is read so that a restart can put them back: without that a quiet
// listener would suddenly get -30 dB at high gain.
#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "aka_cs43131.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define FEED_CORE 1
#define FEED_PRIORITY (configMAX_PRIORITIES - 3)
#define FEED_STACK_BYTES 6144 // the process hook and the taps run on it
#define MONITOR_CORE 0
#define MONITOR_PRIORITY 3
#define MONITOR_STACK_BYTES 4096
#define MONITOR_PERIOD_MS 100
#define JOB_CORE 1
#define JOB_PRIORITY 5
#define JOB_STACK_BYTES 6144
#define EVENT_TIMEOUT_MS 100

static const char *TAG = "audio";

static StaticSemaphore_t lock_storage[AKA_AUDIO_LOCK_COUNT];
static SemaphoreHandle_t locks[AKA_AUDIO_LOCK_COUNT];
static StaticSemaphore_t idle_storage;
static StaticSemaphore_t space_storage;
static SemaphoreHandle_t idle_signal;
static SemaphoreHandle_t space_signal;
static TaskHandle_t feed_task_handle;
static esp_pm_lock_handle_t cpu_lock;
static esp_pm_lock_handle_t awake_lock;
static bool pm_held;

static struct {
    void (*fn)(void *);
    void *arg;
} job;

// Created before app_main so that the first callers cannot race for them.
__attribute__((constructor)) static void create_locks(void)
{
    for (int i = 0; i < AKA_AUDIO_LOCK_COUNT; i++) {
        locks[i] = xSemaphoreCreateMutexStatic(&lock_storage[i]);
    }
    idle_signal = xSemaphoreCreateBinaryStatic(&idle_storage);
    space_signal = xSemaphoreCreateBinaryStatic(&space_storage);
}

void aka_audio_port_lock(aka_audio_lock_t lock)
{
    xSemaphoreTake(locks[lock], portMAX_DELAY);
}

void aka_audio_port_unlock(aka_audio_lock_t lock)
{
    xSemaphoreGive(locks[lock]);
}

// At least one tick, or a short wait would only spin.
static TickType_t ticks(uint32_t ms)
{
    TickType_t count = pdMS_TO_TICKS(ms);
    return count > 0 ? count : 1;
}

// A full semaphore is fine: the waiter is already signalled.
void aka_audio_port_signal_idle(void)
{
    xSemaphoreGive(idle_signal);
}

void aka_audio_port_wait_idle(uint32_t timeout_ms)
{
    xSemaphoreTake(idle_signal, ticks(timeout_ms));
}

void aka_audio_port_signal_space(void)
{
    xSemaphoreGive(space_signal);
}

void aka_audio_port_wait_space(uint32_t timeout_ms)
{
    xSemaphoreTake(space_signal, ticks(timeout_ms));
}

uint32_t aka_audio_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void aka_audio_port_delay_ms(uint32_t ms)
{
    // vTaskDelay(n) can return up to one tick early.
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

static void feed_task(void *arg)
{
    (void)arg;
    for (;;) {
        while (audio_feed_step()) {
        }
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

static void monitor_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(MONITOR_PERIOD_MS));
        audio_monitor_step(aka_audio_port_now_ms());
    }
}

// Without them playback still works, at whatever speed the CPU is set to.
static void create_pm_locks(void)
{
    esp_err_t err = esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "audio_cpu", &cpu_lock);
    if (err == ESP_OK) {
        err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "audio_awake", &awake_lock);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pm lock rc=%s", esp_err_to_name(err));
    }
}

static void pm_apply(esp_pm_lock_handle_t lock, bool on)
{
    if (lock == NULL) {
        return;
    }
    esp_err_t err = on ? esp_pm_lock_acquire(lock) : esp_pm_lock_release(lock);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pm lock %s rc=%s", on ? "acquire" : "release", esp_err_to_name(err));
    }
}

void aka_audio_port_pm_lock(bool on)
{
    if (on == pm_held) {
        return;
    }
    pm_held = on;
    pm_apply(cpu_lock, on);
    pm_apply(awake_lock, on);
}

esp_err_t aka_audio_port_start_tasks(void)
{
    create_pm_locks();
    BaseType_t feed = xTaskCreatePinnedToCore(feed_task, "audio_feed", FEED_STACK_BYTES, NULL,
                                              FEED_PRIORITY, &feed_task_handle, FEED_CORE);
    if (feed != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    BaseType_t monitor = xTaskCreatePinnedToCore(monitor_task, "audio_mon", MONITOR_STACK_BYTES,
                                                 NULL, MONITOR_PRIORITY, NULL, MONITOR_CORE);
    return monitor == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void aka_audio_port_wake_feed(void)
{
    xTaskNotifyGive(feed_task_handle);
}

void *aka_audio_port_alloc_ring(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void job_task(void *arg)
{
    (void)arg;
    job.fn(job.arg);
    vTaskDelete(NULL);
}

esp_err_t aka_audio_port_spawn(void (*fn)(void *arg), void *arg)
{
    job.fn = fn;
    job.arg = arg;
    BaseType_t created = xTaskCreatePinnedToCore(job_task, "audio_job", JOB_STACK_BYTES, NULL,
                                                 JOB_PRIORITY, NULL, JOB_CORE);
    return created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void aka_audio_port_post_fault(const aka_event_audio_fault_t *fault)
{
    esp_err_t err = esp_event_post(AKA_EVENT, AKA_EVENT_AUDIO_FAULT, fault, sizeof(*fault),
                                   pdMS_TO_TICKS(EVENT_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "fault event rc=%s", esp_err_to_name(err));
    }
}

esp_err_t aka_audio_port_dac_format(int rate, int bits)
{
    return aka_cs43131_set_format(rate, bits);
}

esp_err_t aka_audio_port_dac_mute(bool mute)
{
    return aka_cs43131_mute(mute);
}

esp_err_t aka_audio_port_dac_dop(bool dop)
{
    return aka_cs43131_set_dop(dop);
}

static esp_err_t restore_dac(const cs43131_state_t *before)
{
    esp_err_t err = aka_cs43131_set_volume_db(-(float)before->volume_steps / 2.0f);
    if (err == ESP_OK) {
        err = aka_cs43131_set_gain(before->gain);
    }
    if (err == ESP_OK && before->dop) {
        err = aka_cs43131_set_dop(true);
    }
    return err;
}

// The settings are kept here until they are back on the DAC: after a failed
// restart the DAC is off and the driver's own state holds nothing.
esp_err_t aka_audio_port_dac_restart(void)
{
    static cs43131_state_t wanted; // used by one restart at a time
    static bool restore_owed;
    // A DAC that is on has the current settings. One that is off has none,
    // unless a failed restart still owes them.
    aka_cs43131_port_lock();
    if (cs43131_state.on || !restore_owed) {
        wanted = cs43131_state;
    }
    aka_cs43131_port_unlock();
    // A DAC that lost its clock may fail parts of the power-down; the rail goes
    // off anyway, and the init that follows is what has to work.
    esp_err_t err = aka_cs43131_power_down();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "dac power down rc=%s", esp_err_to_name(err));
    }
    err = aka_cs43131_init();
    if (err == ESP_OK && wanted.on) {
        err = restore_dac(&wanted);
        if (err != ESP_OK) {
            // Off rather than on at the defaults, which may be far louder.
            esp_err_t off = aka_cs43131_power_down();
            if (off != ESP_OK) {
                ESP_LOGW(TAG, "dac power down rc=%s", esp_err_to_name(off));
            }
        }
    }
    restore_owed = wanted.on && err != ESP_OK;
    return err;
}
