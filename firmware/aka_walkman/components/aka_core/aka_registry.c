// Module registry. Plain C so the host tests run it unchanged.
#include <string.h>

#include "aka_module.h"
#include "esp_log.h"

#define CORE_TAG "core"
#define BOOT_TAG "aka_walkman"

// Sorted by (priority, name). Written only by constructors, before any task.
static aka_module_t *modules;

static int compare(const aka_module_t *a, const aka_module_t *b)
{
    if (a->priority != b->priority) {
        return a->priority < b->priority ? -1 : 1;
    }
    return strcmp(a->name, b->name);
}

void aka_module_register(aka_module_t *module)
{
    aka_module_t **slot = &modules;
    while (*slot != NULL && compare(*slot, module) <= 0) {
        slot = &(*slot)->next;
    }
    module->next = *slot;
    *slot = module;
}

int aka_modules_run(void)
{
    int failed = 0;
    for (const aka_module_t *module = modules; module != NULL; module = module->next) {
        esp_err_t rc = module->init();
        if (rc == ESP_OK) {
            ESP_LOGI(CORE_TAG, "module %s init rc=%s", module->name, esp_err_to_name(rc));
        } else {
            ESP_LOGE(CORE_TAG, "module %s init rc=%s", module->name, esp_err_to_name(rc));
            failed++;
        }
    }
    return failed;
}

void aka_boot_report(int failed_modules)
{
    ESP_LOGI(BOOT_TAG, "boot ok");
    if (failed_modules > 0) {
        ESP_LOGW(BOOT_TAG, "degraded modules=%d", failed_modules);
    }
}
