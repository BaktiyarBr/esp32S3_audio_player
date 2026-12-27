// Turns the stack on and off and keeps it in step with the setting
// `bluetooth`. One task does that, one request after the other; it and its
// stack (in PSRAM) are made on first use, so a player that never turns
// Bluetooth on spends no memory on it.
#include <stdatomic.h>
#include <string.h>

#include "aka_events.h"
#include "aka_module.h"
#include "aka_ble_priv.h"
#include "aka_settings.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define TASK_STACK_BYTES 6144
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define QUEUE_LENGTH 16
#define POST_TIMEOUT_MS 20
#define BYTES_PER_KB 1024
#define MODULE_PRIORITY 400 // a feature: after the settings and the screens

static const char *TAG = AKA_BLE_TAG;

ESP_EVENT_DEFINE_BASE(AKA_BLE_EVENT);

AKA_SETTING(bluetooth, BOOL, 0, 0, 1, 0);

typedef enum {
    REQUEST_APPLY, // follow the setting
    REQUEST_SET,   // to `on`, and store it
    REQUEST_UNPAIR,
    REQUEST_REJECT,
} request_kind_t;

typedef struct {
    request_kind_t kind;
    bool on;
    bool wait; // someone waits for `result`
    aka_ble_addr_t addr;
} request_t;

static atomic_int state = AKA_BLE_OFF;
static atomic_uint passkey = AKA_BLE_NO_PASSKEY;

static SemaphoreHandle_t lock;   // makes the task once
static SemaphoreHandle_t waiter; // one aka_ble_set() at a time
static SemaphoreHandle_t done;
static StaticSemaphore_t lock_memory, waiter_memory, done_memory;
static QueueHandle_t queue;
static esp_err_t result;   // of the request waited for
static bool stack_is_on;   // the control task's

__attribute__((constructor)) static void create_locks(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
    waiter = xSemaphoreCreateMutexStatic(&waiter_memory);
    done = xSemaphoreCreateBinaryStatic(&done_memory);
}

// ---------------- events and state ----------------

void aka_ble_post(aka_ble_event_id_t id, const void *data, size_t size)
{
    const esp_err_t err =
        esp_event_post(AKA_BLE_EVENT, id, data, size, pdMS_TO_TICKS(POST_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "event %d lost rc=%s", (int)id, esp_err_to_name(err));
    }
}

void aka_ble_post_update(aka_ble_update_step_t step, int percent)
{
    const aka_ble_event_update_t event = {.step = step, .percent = percent};
    aka_ble_post(AKA_BLE_EVENT_UPDATE, &event, sizeof(event));
}

void aka_ble_set_state(aka_ble_state_t next)
{
    if (atomic_exchange(&state, (int)next) != (int)next) {
        aka_ble_post(AKA_BLE_EVENT_STATE, NULL, 0);
    }
}

aka_ble_state_t aka_ble_state(void)
{
    return (aka_ble_state_t)atomic_load(&state);
}

void aka_ble_set_passkey(uint32_t next)
{
    atomic_store(&passkey, next);
}

uint32_t aka_ble_passkey(void)
{
    return atomic_load(&passkey);
}

bool aka_ble_enabled(void)
{
    int32_t on = 0;
    return aka_settings_get_int(AKA_BLE_SETTING, &on) == ESP_OK && on != 0;
}

// ---------------- the control task ----------------

static void store_setting(bool on)
{
    if (aka_ble_enabled() == on) {
        return;
    }
    const esp_err_t err = aka_settings_set_int(AKA_BLE_SETTING, on ? 1 : 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "setting not saved rc=%s", esp_err_to_name(err));
    }
    aka_ble_post(AKA_BLE_EVENT_STATE, NULL, 0); // what a screen shows changed
}

static esp_err_t start(void)
{
    const unsigned before = (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    // The controller cannot run out of memory gracefully: ask first.
    if (before < CONFIG_AKA_BLE_MIN_FREE_KB * BYTES_PER_KB) {
        ESP_LOGE(TAG, "no memory: heap_int=%u, %d KB needed", before,
                 CONFIG_AKA_BLE_MIN_FREE_KB);
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = aka_ble_stack_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "not started rc=%s", esp_err_to_name(err));
        return err;
    }
    stack_is_on = true;
    ESP_LOGI(TAG, "on heap_int=%u before=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), before);
    return ESP_OK;
}

static esp_err_t stop(void)
{
    if (aka_ble_install_busy()) {
        ESP_LOGW(TAG, "an update is being installed, staying on");
        return ESP_ERR_INVALID_STATE;
    }
    aka_ble_stack_stop();
    stack_is_on = false;
    aka_ble_set_state(AKA_BLE_OFF);
    ESP_LOGI(TAG, "off heap_int=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

// A switch that fails puts the setting back to what the stack does.
static esp_err_t switch_to(bool on)
{
    if (on == stack_is_on) {
        store_setting(on);
        return ESP_OK;
    }
    const esp_err_t err = on ? start() : stop();
    store_setting(stack_is_on);
    if (err != ESP_OK && on) {
        aka_ble_post(AKA_BLE_EVENT_START_FAILED, NULL, 0);
    }
    return err;
}

static esp_err_t handle(const request_t *request)
{
    switch (request->kind) {
    case REQUEST_APPLY:
        return switch_to(aka_ble_enabled());
    case REQUEST_SET:
        return switch_to(request->on);
    case REQUEST_UNPAIR:
        if (stack_is_on) {
            aka_ble_stack_unpair(&request->addr);
        }
        return ESP_OK;
    case REQUEST_REJECT:
        if (stack_is_on) {
            aka_ble_stack_reject();
        }
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}

static void control_task(void *arg)
{
    (void)arg;
    for (;;) {
        request_t request;
        if (xQueueReceive(queue, &request, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        const esp_err_t err = handle(&request);
        if (request.wait) {
            result = err;
            (void)xSemaphoreGive(done);
        }
    }
}

static bool task_ready(void)
{
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    if (queue == NULL) {
        queue = xQueueCreate(QUEUE_LENGTH, sizeof(request_t));
        if (queue != NULL &&
            xTaskCreatePinnedToCoreWithCaps(control_task, "ble", TASK_STACK_BYTES, NULL,
                                            TASK_PRIORITY, NULL, TASK_CORE,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            vQueueDelete(queue);
            queue = NULL;
        }
    }
    const bool ready = queue != NULL;
    (void)xSemaphoreGive(lock);
    return ready;
}

static esp_err_t post(const request_t *request)
{
    if (!task_ready()) {
        ESP_LOGE(TAG, "no memory for the control task");
        return ESP_ERR_NO_MEM;
    }
    if (xQueueSend(queue, request, pdMS_TO_TICKS(POST_TIMEOUT_MS)) != pdTRUE) {
        ESP_LOGE(TAG, "request %d lost", (int)request->kind);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t aka_ble_enable(bool on)
{
    return post(&(request_t){.kind = REQUEST_SET, .on = on});
}

esp_err_t aka_ble_set(bool on)
{
    (void)xSemaphoreTake(waiter, portMAX_DELAY);
    esp_err_t err = post(&(request_t){.kind = REQUEST_SET, .on = on, .wait = true});
    if (err == ESP_OK) {
        (void)xSemaphoreTake(done, portMAX_DELAY);
        err = result;
    }
    (void)xSemaphoreGive(waiter);
    return err;
}

void aka_ble_reject_pairing(void)
{
    (void)post(&(request_t){.kind = REQUEST_REJECT}); // a lost one is logged
}

// ---------------- paired devices ----------------

int aka_ble_bonds(aka_ble_addr_t *out, int max)
{
    const aka_ble_bonds_t bonds = aka_ble_store_bonds();
    const int count = bonds.count < max ? bonds.count : max;
    for (int i = 0; i < count; i++) {
        out[i] = bonds.addr[i];
    }
    return count;
}

// The list first: that is what `ble list` shows. The keys and a connection go
// now if the stack is on, else at its next start.
static void unpair(const aka_ble_addr_t *addr)
{
    if (aka_ble_state() != AKA_BLE_OFF) {
        (void)post(&(request_t){.kind = REQUEST_UNPAIR, .addr = *addr});
    }
}

esp_err_t aka_ble_forget(const aka_ble_addr_t *addr)
{
    const esp_err_t err = aka_ble_store_remove(addr);
    if (err == ESP_OK) {
        unpair(addr);
        aka_ble_post(AKA_BLE_EVENT_BONDS, NULL, 0);
    }
    return err;
}

esp_err_t aka_ble_forget_all(void)
{
    const aka_ble_bonds_t bonds = aka_ble_store_bonds();
    const esp_err_t err = aka_ble_store_clear();
    if (err == ESP_OK) {
        for (int i = 0; i < bonds.count; i++) {
            unpair(&bonds.addr[i]);
        }
        aka_ble_post(AKA_BLE_EVENT_BONDS, NULL, 0);
    }
    return err;
}

// ---------------- the module ----------------

static void on_setting(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_event_setting_t *changed = data;
    if (strcmp(changed->key, AKA_BLE_SETTING) == 0) {
        (void)post(&(request_t){.kind = REQUEST_APPLY}); // a lost one is logged
    }
}

static esp_err_t ble_init(void)
{
    const esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SETTING_CHANGED,
                                                     on_setting, NULL);
    if (err != ESP_OK) {
        return err;
    }
    return aka_ble_enabled() ? post(&(request_t){.kind = REQUEST_APPLY}) : ESP_OK;
}

AKA_MODULE(aka_ble, ble_init, MODULE_PRIORITY);
