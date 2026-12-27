// TinyUSB's configuration. No class is enabled: the sound card
// (aka_uac_class.c) and the mass storage drive (aka_usb_msc) bring their own
// drivers, so this serves both. There is one build of TinyUSB, and this
// component's file configures it.
#pragma once

#define CFG_TUSB_OS OPT_OS_FREERTOS
#define CFG_TUSB_OS_INC_PATH freertos/
#define CFG_TUSB_RHPORT0_MODE OPT_MODE_DEVICE
#define CFG_TUSB_DEBUG 0
#define CFG_TUD_ENABLED 1
#define CFG_TUD_ENDPOINT0_SIZE 64
