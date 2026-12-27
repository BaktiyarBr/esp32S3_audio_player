// The registry of stacks and the switch from one to the next. Plain C, tested on
// the host.
#include <string.h>

#include "aka_mode_priv.h"
#include "esp_log.h"

#define TAG AKA_MODE_TAG
#define BYTES_PER_KB 1024u
#define BYTES_PER_MB (1024u * 1024u)

// Sorted by name. Written only by constructors, before any task.
static aka_mode_stack_t *stacks;
// NULL: the local stack, as after boot. Written with the port's lock held, read
// from any task.
static aka_mode_stack_t *current;
// Behind the port's enter and exit: what was asked for and not taken up, and
// whether a task is there to take it.
static aka_mode_stack_t *asked;
static bool asking;

// The local player is always there: it has nothing to start or to stop.
AKA_MODE_STACK(AKA_MODE_LOCAL, NULL, NULL, {.ble_ok = true});

void aka_mode_register(aka_mode_stack_t *stack)
{
    aka_mode_stack_t **slot = &stacks;
    while (*slot != NULL && strcmp((*slot)->name, stack->name) <= 0) {
        slot = &(*slot)->next;
    }
    stack->next = *slot;
    *slot = stack;
}

aka_mode_stack_t *aka_mode_find(const char *name)
{
    aka_mode_stack_t *stack = stacks;
    while (stack != NULL && strcmp(stack->name, name) != 0) {
        stack = stack->next;
    }
    return stack;
}

const aka_mode_stack_t *aka_mode_next(const aka_mode_stack_t *stack)
{
    return stack == NULL ? stacks : stack->next;
}

static aka_mode_stack_t *running(void)
{
    aka_mode_stack_t *stack = __atomic_load_n(&current, __ATOMIC_ACQUIRE);
    return stack != NULL ? stack : aka_mode_find(AKA_MODE_LOCAL);
}

const char *aka_mode_current(void)
{
    return running()->name;
}

bool aka_mode_ble_ok(void)
{
    return running()->needs.ble_ok;
}

bool aka_mode_ask(aka_mode_stack_t *next)
{
    aka_mode_port_enter();
    const bool needs_task = !asking;
    asked = next;
    asking = true;
    aka_mode_port_exit();
    return needs_task;
}

aka_mode_stack_t *aka_mode_take(void)
{
    aka_mode_port_enter();
    aka_mode_stack_t *next = asked;
    asked = NULL;
    asking = next != NULL;
    aka_mode_port_exit();
    return next;
}

aka_mode_stack_t *aka_mode_ask_failed(void)
{
    aka_mode_port_enter();
    aka_mode_stack_t *dropped = asked;
    asked = NULL;
    asking = false;
    aka_mode_port_exit();
    return dropped;
}

const char *aka_mode_reason(aka_mode_result_t result)
{
    static const char *const REASONS[] = {
        [AKA_MODE_OK] = "ok",
        [AKA_MODE_UNKNOWN] = "unknown mode",
        [AKA_MODE_NO_MEMORY] = "no memory",
        [AKA_MODE_USB_BUSY] = "usb busy",
        [AKA_MODE_WIFI_BUSY] = "wifi busy",
        [AKA_MODE_STUCK] = "mode busy",
        [AKA_MODE_START_FAILED] = "start failed",
    };
    return REASONS[result];
}

static bool pending(const aka_mode_stack_t *stack)
{
    return __atomic_load_n(&stack->stop_pending, __ATOMIC_ACQUIRE);
}

// Whether a stack that did not stop may still use something that `next` needs.
static aka_mode_result_t conflict(const aka_mode_stack_t *next)
{
    if (pending(next)) {
        return AKA_MODE_STUCK;
    }
    for (const aka_mode_stack_t *stack = stacks; stack != NULL; stack = stack->next) {
        if (!pending(stack)) {
            continue;
        }
        if (next->needs.usb_otg && stack->needs.usb_otg) {
            return AKA_MODE_USB_BUSY;
        }
        if (next->needs.wifi && stack->needs.wifi) {
            return AKA_MODE_WIFI_BUSY;
        }
    }
    return AKA_MODE_OK;
}

// `freed` is what a stack that is still running gives back when it stops, NULL
// if it has stopped.
static bool fits(const aka_mode_stack_t *next, const aka_mode_needs_t *freed)
{
    const aka_mode_needs_t none = {0};
    const aka_mode_needs_t *back = freed != NULL ? freed : &none;
    const size_t psram = (size_t)next->needs.psram_mb * BYTES_PER_MB;
    const size_t internal = (size_t)next->needs.internal_kb * BYTES_PER_KB;
    if (psram > 0
        && aka_mode_port_free_psram() + (size_t)back->psram_mb * BYTES_PER_MB < psram) {
        return false;
    }
    return internal == 0
           || aka_mode_port_free_internal() + (size_t)back->internal_kb * BYTES_PER_KB
                  >= internal;
}

static aka_mode_result_t start(aka_mode_stack_t *stack)
{
    // Before start_fn: with what it takes, there may be no RAM left to stop it.
    if (stack->stop != NULL && !aka_mode_port_prepare_stop(stack)) {
        ESP_LOGE(TAG, "start name=%s: no memory for its stop task", stack->name);
        return AKA_MODE_NO_MEMORY;
    }
    const esp_err_t err = stack->start != NULL ? stack->start() : ESP_OK;
    if (err == ESP_OK) {
        return AKA_MODE_OK;
    }
    if (stack->stop != NULL) {
        aka_mode_port_discard_stop(stack);
    }
    ESP_LOGE(TAG, "start name=%s rc=%s", stack->name, esp_err_to_name(err));
    return err == ESP_ERR_NO_MEM ? AKA_MODE_NO_MEMORY : AKA_MODE_START_FAILED;
}

static void stop(aka_mode_stack_t *stack)
{
    if (stack->stop != NULL && !aka_mode_port_stop(stack, AKA_MODE_STOP_TIMEOUT_MS)) {
        ESP_LOGW(TAG, "warn stop timeout name=%s", stack->name);
    }
    aka_mode_port_settle();
}

static void became(const aka_mode_stack_t *old, aka_mode_stack_t *next, bool remember)
{
    __atomic_store_n(&current, next, __ATOMIC_RELEASE);
    if (remember) {
        aka_mode_port_store(next->name);
    }
    aka_mode_port_changed(old->name, next->name);
}

// After a switch that failed with the old stack already stopped: it is started
// again, and if that cannot be done the local player is what is left.
static void restore(aka_mode_stack_t *old, bool remember)
{
    if (!pending(old) && start(old) == AKA_MODE_OK) {
        return; // as it was
    }
    became(old, aka_mode_find(AKA_MODE_LOCAL), remember);
}

static void log_switched(const char *old_name, const char *new_name, uint32_t ms)
{
    ESP_LOGI(TAG, "%s -> %s ok free_int=%u free_psram=%u ms=%u", old_name, new_name,
             (unsigned)aka_mode_port_free_internal(), (unsigned)aka_mode_port_free_psram(),
             (unsigned)ms);
}

// Lock held.
static aka_mode_result_t change(aka_mode_stack_t *next, bool remember)
{
    aka_mode_stack_t *old = running();
    if (next == old) {
        if (remember) {
            aka_mode_port_store(next->name);
        }
        log_switched(old->name, next->name, 0);
        return AKA_MODE_OK;
    }
    aka_mode_result_t result = conflict(next);
    if (result == AKA_MODE_OK && !fits(next, &old->needs)) {
        result = AKA_MODE_NO_MEMORY;
    }
    if (result != AKA_MODE_OK) {
        return result; // nothing has been touched
    }
    const uint32_t began = aka_mode_port_now_ms();
    aka_mode_port_pause_player();
    stop(old);
    result = conflict(next); // the old one may not have stopped
    if (result == AKA_MODE_OK && !fits(next, NULL)) {
        result = AKA_MODE_NO_MEMORY;
    }
    if (result == AKA_MODE_OK) {
        result = start(next);
    }
    if (result != AKA_MODE_OK) {
        restore(old, remember);
        return result;
    }
    became(old, next, remember);
    log_switched(old->name, next->name, aka_mode_port_now_ms() - began);
    return AKA_MODE_OK;
}

aka_mode_result_t aka_mode_switch(aka_mode_stack_t *next, bool remember)
{
    aka_mode_port_lock();
    const char *old_name = running()->name;
    const aka_mode_result_t result = change(next, remember);
    if (result != AKA_MODE_OK) {
        ESP_LOGE(TAG, "%s -> %s failed: %s, now %s", old_name, next->name,
                 aka_mode_reason(result), running()->name);
    }
    aka_mode_port_unlock();
    return result;
}

aka_mode_result_t aka_mode_set(const char *name)
{
    aka_mode_stack_t *next = name != NULL ? aka_mode_find(name) : NULL;
    return next != NULL ? aka_mode_switch(next, true) : AKA_MODE_UNKNOWN;
}

const char *aka_mode_boot_target(const char *boot_mode, const char *last_mode)
{
    const char *wanted = strcmp(boot_mode, "last") == 0 ? last_mode : boot_mode;
    const aka_mode_stack_t *stack = aka_mode_find(wanted);
    if (stack == NULL) {
        ESP_LOGW(TAG, "boot mode not there name=%s", wanted);
        return AKA_MODE_LOCAL;
    }
    return stack->name;
}

void aka_mode_reset(void)
{
    current = NULL;
    asked = NULL;
    asking = false;
    for (aka_mode_stack_t *stack = stacks; stack != NULL; stack = stack->next) {
        stack->stop_pending = false;
    }
}
