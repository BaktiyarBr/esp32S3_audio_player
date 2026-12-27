// The class driver (aka_uac_class.c), for aka_uac_usb.c.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_uac_flow.h"
#include "aka_uac_priv.h"
#include "device/usbd_pvt.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct {
    const aka_uac_formats_t *formats;
    const uint8_t *config_desc; // stays valid until aka_uac_class_stop()
    size_t config_len;
    aka_uac_ring_t *ring;
    TaskHandle_t feeder;
    bool windows;
} aka_uac_class_config_t;

// Before TinyUSB starts, and after it has ended.
esp_err_t aka_uac_class_start(const aka_uac_class_config_t *config);
void aka_uac_class_stop(void);

const usbd_class_driver_t *aka_uac_class_driver(void);
// What the host has set; `*generation` changes with the rate and the format.
aka_uac_host_t aka_uac_class_host(uint32_t *generation);
uint32_t aka_uac_class_dropped(void);
void aka_uac_class_set_missing(int32_t frames);
