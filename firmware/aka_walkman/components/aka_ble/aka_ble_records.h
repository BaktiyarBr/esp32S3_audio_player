// What NimBLE stores about other devices: keys, subscriptions, client features.
// NimBLE writes and deletes these on a peer's word alone, so both go through
// aka_ble_policy first. Host task only.
#pragma once

#include "aka_ble.h"
#include "host/ble_hs.h"

aka_ble_addr_t aka_ble_from_nimble(const ble_addr_t *addr);
ble_addr_t aka_ble_to_nimble(const aka_ble_addr_t *addr);

// Takes over NimBLE's store callbacks. After ble_store_config_init().
void aka_ble_records_hook(void);
// The device on the current connection once it passed aka_ble_policy_link();
// NULL when there is none.
void aka_ble_records_trust(const aka_ble_addr_t *peer);
const aka_ble_addr_t *aka_ble_records_trusted(void);
// Removes everything stored about a device. A NimBLE error code.
int aka_ble_records_forget(const aka_ble_addr_t *peer);

// A saved device pairs again, and NimBLE goes on only without its old keys.
// They are set aside, in NVS in case the power goes, until the new pairing has
// proved itself. Nonzero: they stay where they are.
int aka_ble_records_set_aside(const ble_addr_t *peer);
// The new pairing failed: the old keys come back.
void aka_ble_records_restore(void);
// The new keys took over.
void aka_ble_records_keep(void);
// At the start, before the list is matched against the keys.
void aka_ble_records_recover(void);
