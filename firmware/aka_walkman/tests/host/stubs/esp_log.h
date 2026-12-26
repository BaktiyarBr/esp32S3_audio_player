// Host stand-in for esp_log.h: prints like the board and keeps a copy that
// tests can assert on (host_log.h).
#pragma once

#include "host_log.h"

#define ESP_LOGE(tag, ...) aka_host_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) aka_host_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) aka_host_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) aka_host_log('D', tag, __VA_ARGS__)
