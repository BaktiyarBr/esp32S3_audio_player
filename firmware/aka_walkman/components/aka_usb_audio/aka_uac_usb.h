// The USB side on the board: the PHY of port J2, TinyUSB, the descriptors and
// the sound card's class driver.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_uac_flow.h"
#include "aka_uac_stream.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct {
    aka_uac_ring_t *ring; // where received packets go
    TaskHandle_t feeder;  // notified for every packet
    bool windows;         // the feedback format that Windows expects
} aka_uac_usb_config_t;

// What the host does at the moment.
typedef struct {
    bool connected; // set up by a host and not suspended
    aka_uac_format_t format;
    bool mute;
    int16_t volume;         // 1/256 dB, 0 or less
    uint32_t rate;          // of the clock, also while nothing streams
    uint32_t ring_overflows; // packets dropped since the start
} aka_uac_usb_state_t;

// The sound card appears on port J2. `ring` and `feeder` stay the caller's.
esp_err_t aka_uac_usb_start(const aka_uac_usb_config_t *config);
// Disconnects and gives the port back to USB-Serial/JTAG. ESP_ERR_TIMEOUT: the
// task did not end and everything stays as it is.
esp_err_t aka_uac_usb_stop(void);
aka_uac_usb_state_t aka_uac_usb_state(void);
// How many frames fewer than wanted are buffered; goes into the feedback.
void aka_uac_usb_set_missing(int32_t frames);
