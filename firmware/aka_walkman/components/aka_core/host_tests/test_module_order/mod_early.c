#include "aka_module.h"
#include "order_log.h"

static esp_err_t early_init(void)
{
    order_log_add(0);
    return ESP_OK;
}

AKA_MODULE(early, early_init, 0);
