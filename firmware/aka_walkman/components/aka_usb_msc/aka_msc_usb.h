// The USB side on the board: the PHY of port J2, TinyUSB, the descriptors and
// the mass storage class on top of aka_msc_bot.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// The computer gets a drive of `sectors` sectors, backed by aka_msc_card.h.
// `ejected` is called in the USB task when the computer ejects it.
esp_err_t aka_msc_usb_start(uint32_t sectors, void (*ejected)(void));
// Disconnects and gives the port back to USB-Serial/JTAG. A transfer to the
// card that is under way is finished first. false: the task did not end.
bool aka_msc_usb_stop(void);
// Whether the computer has configured the drive.
bool aka_msc_usb_connected(void);
