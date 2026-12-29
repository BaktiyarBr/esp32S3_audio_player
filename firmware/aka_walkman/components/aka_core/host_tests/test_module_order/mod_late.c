#include "aka_module.h"
#include "order_log.h"

static esp_err_t late_init(void)
{
    order_log_add(200);
    return ESP_OK;
}

AKA_MODULE(late, late_init, 200);
