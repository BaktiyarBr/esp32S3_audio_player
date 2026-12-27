// Who has the card: the player or the computer, never both. The order of the
// steps there and back. Plain C behind aka_msc_port_t, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_MSC_TAG "usb"

typedef struct {
    void (*stop_player)(void);
    // Waits for whoever writes to the card and unmounts it. An error: someone
    // still writes, and the card stays mounted.
    esp_err_t (*release_card)(void);
    // The card for the computer: powered up, nothing mounted.
    esp_err_t (*open_card)(uint32_t *sectors);
    void (*close_card)(void);
    // The computer sees the drive; ended by stop_usb().
    esp_err_t (*start_usb)(uint32_t sectors);
    // false: it did not end, and may still use the card.
    bool (*stop_usb)(void);
    // Mounts the card again for the player and has the library rescanned.
    void (*return_card)(void);
    void (*show)(bool on);
} aka_msc_port_t;

// The start_fn and stop_fn of the mode "usb_storage".
// ESP_ERR_NOT_SUPPORTED: built without CONFIG_AKA_USB_AVAILABLE.
// ESP_ERR_NOT_FOUND: no card. ESP_ERR_INVALID_STATE: USB from before is stuck.
// ESP_ERR_TIMEOUT: a file on the card stayed open for writing.
esp_err_t aka_msc_session_start(const aka_msc_port_t *port);
// ESP_ERR_TIMEOUT: USB did not stop; the card stays away from the player.
esp_err_t aka_msc_session_stop(const aka_msc_port_t *port);

// True from before the player lets go of the card until it gets it back.
// From any task.
bool aka_msc_session_owns_card(void);
