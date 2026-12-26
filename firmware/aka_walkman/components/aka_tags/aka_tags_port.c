// The device half of aka_tags_yield().
#include "aka_tags_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void aka_tags_yield(void)
{
    vTaskDelay(1);
}
