// The list of paired devices, oldest first. Plain C, tested on the host.
// Every function returns a changed copy.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_ble.h"

#define AKA_BLE_BOND_TEXT_BYTES 14 // type digit and 12 hex digits, with the terminator
// The whole list: the entries, the commas and the terminator.
#define AKA_BLE_BONDS_TEXT_BYTES (AKA_BLE_BONDS_MAX * AKA_BLE_BOND_TEXT_BYTES)

typedef struct {
    int count;
    aka_ble_addr_t addr[AKA_BLE_BONDS_MAX];
} aka_ble_bonds_t;

bool aka_ble_addr_equal(const aka_ble_addr_t *a, const aka_ble_addr_t *b);
// The place of `addr` in the list, or -1.
int aka_ble_bonds_find(const aka_ble_bonds_t *bonds, const aka_ble_addr_t *addr);
// `addr` becomes the newest entry. A full list drops its oldest, which goes to
// `evicted`; `did_evict` says whether one did. Both may be NULL.
aka_ble_bonds_t aka_ble_bonds_add(aka_ble_bonds_t bonds, const aka_ble_addr_t *addr,
                                  aka_ble_addr_t *evicted, bool *did_evict);
aka_ble_bonds_t aka_ble_bonds_remove(aka_ble_bonds_t bonds, const aka_ble_addr_t *addr);

// The stored form of one address and of the list.
void aka_ble_bond_format(const aka_ble_addr_t *addr, char out[AKA_BLE_BOND_TEXT_BYTES]);
bool aka_ble_bond_parse(const char *text, aka_ble_addr_t *out);
void aka_ble_bonds_format(const aka_ble_bonds_t *bonds, char out[AKA_BLE_BONDS_TEXT_BYTES]);
// Entries that cannot be read, doubles and entries past the limit are left out.
aka_ble_bonds_t aka_ble_bonds_parse(const char *text);
