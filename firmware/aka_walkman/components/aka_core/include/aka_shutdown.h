// Ordered shutdown handlers, run before the board powers off or restarts.
//
//   static esp_err_t sd_unmount(void) { ... }
//   AKA_SHUTDOWN(sd, sd_unmount, 200);
//
// Priorities (ascending order of execution): 0-99 save state, 100-199 stop
// audio, 200-299 unmount storage, 300 and up hardware off.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef esp_err_t (*aka_shutdown_fn)(void);

// Registry node; only AKA_SHUTDOWN creates these.
typedef struct aka_shutdown {
    const char *name;
    aka_shutdown_fn fn;
    int priority;
    struct aka_shutdown *next;
    void *port; // per-handler state of the runner
} aka_shutdown_t;

void aka_shutdown_register(aka_shutdown_t *handler);

// Runs all handlers. They share the time budget `timeout_ms`; a handler that
// exceeds what is left is logged and left behind. Later handlers still get a
// short slice each, so "hardware off" is never skipped. Calls from several tasks
// run one after the other. A handler must not call this itself.
void aka_shutdown_run(uint32_t timeout_ms);

#define AKA_SHUTDOWN(name_, fn_, priority_)                                        \
    static aka_shutdown_t aka_shutdown_node_##name_ = {                            \
        .name = #name_, .fn = (fn_), .priority = (priority_)};                     \
    __attribute__((constructor)) static void aka_shutdown_register_##name_(void)   \
    {                                                                              \
        aka_shutdown_register(&aka_shutdown_node_##name_);                         \
    }                                                                              \
    _Static_assert((priority_) >= 0, "shutdown priority must not be negative")
