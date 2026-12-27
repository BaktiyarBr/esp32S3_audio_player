// The only way from other tasks into the host task: the switch and the remote
// commands, posted as events while the host task runs.
#include <string.h>

#include "aka_phone_gate.h"
#include "aka_phone_priv.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nimble/nimble_port.h"

#define APPLY_WAIT_MS 1000

static const char *TAG = "ams";

// Behind `gate`.
static SemaphoreHandle_t gate;
static StaticSemaphore_t gate_memory, applied_memory;
static SemaphoreHandle_t applied;
static bool running; // the host task takes events
static bool hooked;  // the host task has been here
static bool ready;   // the remote command characteristic is there
static uint32_t offered;
static uint8_t commands[AKA_PHONE_COMMANDS_MAX];
static int command_count;

// Made and ended by the host task.
static struct ble_npl_event apply_event, command_event;
static aka_phone_gate_apply_fn apply_fn;
static aka_phone_gate_command_fn command_fn;

__attribute__((constructor)) static void create_locks(void)
{
    gate = xSemaphoreCreateMutexStatic(&gate_memory);
    applied = xSemaphoreCreateBinaryStatic(&applied_memory);
}

static void lock(void)
{
    (void)xSemaphoreTake(gate, portMAX_DELAY);
}

static void unlock(void)
{
    (void)xSemaphoreGive(gate);
}

// ---------------- the host task's side ----------------

static void on_apply(struct ble_npl_event *event)
{
    (void)event;
    apply_fn();
    (void)xSemaphoreGive(applied);
}

static void on_command(struct ble_npl_event *event)
{
    (void)event;
    uint8_t wanted[AKA_PHONE_COMMANDS_MAX];
    lock();
    const int count = command_count;
    memcpy(wanted, commands, (size_t)count);
    command_count = 0;
    unlock();
    for (int i = 0; i < count; i++) {
        command_fn(wanted[i]);
    }
}

void aka_phone_gate_open(aka_phone_gate_apply_fn apply, aka_phone_gate_command_fn command)
{
    apply_fn = apply;
    command_fn = command;
    ble_npl_event_init(&apply_event, on_apply, NULL);
    ble_npl_event_init(&command_event, on_command, NULL);
    lock();
    running = true;
    hooked = true;
    unlock();
}

void aka_phone_gate_close(void)
{
    lock();
    running = false;
    ready = false;
    command_count = 0;
    unlock();
    ble_npl_event_deinit(&apply_event);
    ble_npl_event_deinit(&command_event);
}

void aka_phone_gate_ready(bool now_ready, uint32_t now_offered)
{
    lock();
    ready = now_ready;
    offered = now_offered;
    command_count = 0;
    unlock();
}

// ---------------- the other tasks' side ----------------

esp_err_t aka_phone_link_init(void)
{
    return gate != NULL && applied != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

bool aka_phone_link_hooked(void)
{
    lock();
    const bool been = hooked;
    unlock();
    return been;
}

void aka_phone_link_apply(bool wait)
{
    lock();
    const bool posted = running; // else the host task looks when it starts
    if (posted) {
        (void)xSemaphoreTake(applied, 0);
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &apply_event);
    }
    unlock();
    if (posted && wait && xSemaphoreTake(applied, pdMS_TO_TICKS(APPLY_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "the switch takes longer");
    }
}

static bool needs_offer(aka_ams_command_t command)
{
    return command == AKA_AMS_CMD_LIKE || command == AKA_AMS_CMD_DISLIKE;
}

esp_err_t aka_phone_link_command(aka_ams_command_t command, int times)
{
    esp_err_t err = ESP_OK;
    lock();
    if (!running || !ready) {
        err = ESP_ERR_INVALID_STATE; // no iPhone
    } else if (needs_offer(command) && (offered & (1u << command)) == 0) {
        err = ESP_ERR_NOT_SUPPORTED;
    } else {
        for (int i = 0; i < times && command_count < AKA_PHONE_COMMANDS_MAX; i++) {
            commands[command_count++] = (uint8_t)command;
        }
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &command_event);
    }
    unlock();
    return err;
}
