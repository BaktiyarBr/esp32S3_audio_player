// TinyUSB's configuration when this component is the only USB role in the
// image; CMakeLists.txt leaves it out when aka_usb_audio brings its own. The
// mass storage class is our own (aka_msc_usb.c), so no class is enabled here
// and any other configuration will do as well.
#pragma once

#define CFG_TUSB_OS OPT_OS_FREERTOS
#define CFG_TUSB_OS_INC_PATH freertos/
#define CFG_TUSB_RHPORT0_MODE OPT_MODE_DEVICE
#define CFG_TUSB_DEBUG 0
#define CFG_TUD_ENABLED 1
#define CFG_TUD_ENDPOINT0_SIZE 64
