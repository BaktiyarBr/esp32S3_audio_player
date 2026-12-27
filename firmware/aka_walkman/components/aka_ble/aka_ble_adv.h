// What to advertise when nobody is connected. Plain C, tested on the host.
#pragma once

#include <stdbool.h>

#include "aka_ble_bonds.h"

#define AKA_BLE_DIRECTED_MS 10000

typedef struct {
    bool directed;       // at `peer` only, else open to every device
    aka_ble_addr_t peer; // when directed
    int duration_ms;     // 0: until something happens
} aka_ble_adv_t;

// The first step: directed at the last device for 10 s if there is a paired one
// (`last` may be NULL or forgotten; then the newest bond), else undirected.
aka_ble_adv_t aka_ble_adv_first(const aka_ble_bonds_t *bonds, const aka_ble_addr_t *last);
// What follows when the duration of a step has run out: undirected, for good.
aka_ble_adv_t aka_ble_adv_next(void);
