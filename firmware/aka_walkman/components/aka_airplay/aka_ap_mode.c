// Mode "airplay" (ticket 035) and its settings.
#include "aka_airplay_priv.h"
#include "aka_ap_glue.h"
#include "aka_mode.h"
#include "aka_settings.h"

// The name senders see; taken up when the mode starts.
AKA_SETTING(device_name, STRING, "aka_walkman", 1, AKA_AP_DEVICE_NAME_MAX, 0);
// 44.1 kHz streams are resampled to 48 kHz.
AKA_SETTING(airplay_48k, BOOL, 0, 0, 1, 0);

// What is checked before the start: the receiver's buffers in PSRAM, and our
// tasks and sockets in internal RAM. Not with BLE on: the mode refuses
// to start, and ends if BLE is turned on in it (aka_ap_ctrl.c).
AKA_MODE_STACK("airplay", aka_ap_ctrl_start, aka_ap_ctrl_stop,
               {.wifi = true, .ble_ok = false, .psram_mb = 2, .internal_kb = 36});
