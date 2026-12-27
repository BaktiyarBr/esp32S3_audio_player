// Whether the display shows something that the user has to read, with no
// control to touch: the Wi-Fi setup network's name and password, or a Bluetooth
// passkey. Plain C, tested on the host.
#include "aka_pm_priv.h"
#include "sdkconfig.h"

#if CONFIG_AKA_BLE
#include "aka_ble.h"
#endif
#if CONFIG_AKA_WIFI
#include "../aka_wifi/aka_wifi_priv.h"
#endif

bool aka_pm_waiting_for_user(void)
{
#if CONFIG_AKA_WIFI
    if (aka_wifi_core_status().ap) {
        return true;
    }
#endif
#if CONFIG_AKA_BLE
    if (aka_ble_passkey() != AKA_BLE_NO_PASSKEY) {
        return true;
    }
#endif
    return false;
}
