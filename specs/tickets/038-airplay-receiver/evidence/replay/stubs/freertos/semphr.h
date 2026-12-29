#pragma once
#include "freertos/FreeRTOS.h"
typedef void *SemaphoreHandle_t;
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void){return (void *)1;}
static inline int xSemaphoreTake(SemaphoreHandle_t s, TickType_t t){(void)s;(void)t;return 0;}
static inline int xSemaphoreGive(SemaphoreHandle_t s){(void)s;return 1;}
static inline void vSemaphoreDelete(SemaphoreHandle_t s){(void)s;}
