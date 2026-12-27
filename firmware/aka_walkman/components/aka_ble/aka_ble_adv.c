#include "aka_ble_adv.h"

aka_ble_adv_t aka_ble_adv_next(void)
{
    return (aka_ble_adv_t){.directed = false, .duration_ms = 0};
}

aka_ble_adv_t aka_ble_adv_first(const aka_ble_bonds_t *bonds, const aka_ble_addr_t *last)
{
    if (bonds->count == 0) {
        return aka_ble_adv_next();
    }
    const bool known = last != NULL && aka_ble_bonds_find(bonds, last) >= 0;
    return (aka_ble_adv_t){
        .directed = true,
        .peer = known ? *last : bonds->addr[bonds->count - 1],
        .duration_ms = AKA_BLE_DIRECTED_MS,
    };
}
