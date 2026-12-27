#pragma once
#include "freertos/FreeRTOS.h"
static inline void vTaskDelay(TickType_t t){(void)t;}
static inline TickType_t xTaskGetTickCount(void){return 0;}
