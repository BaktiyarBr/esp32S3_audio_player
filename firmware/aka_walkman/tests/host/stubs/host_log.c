#include "host_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"

#define CAPTURE_SIZE 8192

static char capture[CAPTURE_SIZE];

void aka_host_log(char level, const char *tag, const char *format, ...)
{
    char message[256];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    printf("%c %s: %s\n", level, tag, message);
    size_t used = strlen(capture);
    snprintf(capture + used, sizeof(capture) - used, "%c %s: %s\n", level, tag, message);
}

const char *aka_host_log_text(void)
{
    return capture;
}

void aka_host_log_reset(void)
{
    capture[0] = '\0';
}

const char *esp_err_to_name(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return "ESP_OK";
    case ESP_FAIL: return "ESP_FAIL";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_TIMEOUT: return "ESP_ERR_TIMEOUT";
    case ESP_ERR_INVALID_RESPONSE: return "ESP_ERR_INVALID_RESPONSE";
    default: return "UNKNOWN ERROR";
    }
}
