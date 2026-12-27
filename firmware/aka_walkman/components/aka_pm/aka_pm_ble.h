// What a Bluetooth update means for power saving. Plain C, tested on the host.
#pragma once

#include <stdbool.h>

#include "aka_ble.h"

// Whether the player has to stay on after this step of an update. A transfer
// that is aborted, refused or times out ends with FAILED; one that succeeds
// ends with the restart.
static inline bool aka_pm_ble_step_holds(aka_ble_update_step_t step)
{
    return step != AKA_BLE_UPDATE_FAILED;
}
