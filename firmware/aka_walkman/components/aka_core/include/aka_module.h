// Module registry: a component adds a feature without any edit to main/.
//
//   static esp_err_t sd_init(void) { ... }
//   AKA_MODULE(sd, sd_init, 100);
//
// Every registered init_fn runs once at boot, in ascending priority (equal
// priorities in name order). Scale: 0-99 core, 100-199 drivers, 200-299
// services, 300 and up features.
#pragma once

#include "esp_err.h"

typedef esp_err_t (*aka_module_init_fn)(void);

// Registry node; only AKA_MODULE creates these.
typedef struct aka_module {
    const char *name;
    aka_module_init_fn init;
    int priority;
    struct aka_module *next;
} aka_module_t;

void aka_module_register(aka_module_t *module);

// Runs all modules and logs each result. Returns how many failed.
int aka_modules_run(void);

// Logs `boot ok`, then `degraded modules=<n>` if any module failed.
void aka_boot_report(int failed_modules);

#define AKA_MODULE(name_, init_fn_, priority_)                                  \
    static aka_module_t aka_module_node_##name_ = {                             \
        .name = #name_, .init = (init_fn_), .priority = (priority_)};           \
    __attribute__((constructor)) static void aka_module_register_##name_(void)  \
    {                                                                           \
        aka_module_register(&aka_module_node_##name_);                          \
    }                                                                           \
    _Static_assert((priority_) >= 0, "module priority must not be negative")
