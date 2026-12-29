#include "aka_module.h"
#include "order_log.h"

static esp_err_t middle_init(void)
{
    order_log_add(100);
    return ESP_OK;
}

AKA_MODULE(middle, middle_init, 100);
