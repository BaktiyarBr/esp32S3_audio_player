// Host stand-in: the log goes to stdout, stamped with CLOCK_MONOTONIC seconds.
#pragma once

void board_log(char level, const char *tag, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

#define ESP_LOGE(tag, ...) board_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) board_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) board_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) ((void)0)
