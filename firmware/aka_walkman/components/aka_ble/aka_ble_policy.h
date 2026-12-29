// Who may do what: the decisions behind pairing, saved records and forgetting.
// Plain C without NimBLE types, tested on the host.
#pragma once

#include "aka_ble_bonds.h"

// The all-zero address is nobody's, but a device can claim it, and NimBLE reads
// it as "any device": it would match, replace and delete the records of others.
bool aka_ble_addr_is_nobody(const aka_ble_addr_t *addr);

// The state of a connection once encryption has been tried.
typedef struct {
    bool succeeded;
    bool encrypted;
    bool authenticated; // a passkey was typed, now or when the key was made
    bool pairing;       // the passkey is on the screen for this connection
} aka_ble_link_t;

typedef enum {
    AKA_BLE_LINK_REFUSED,  // failed or without a passkey: disconnect
    AKA_BLE_LINK_UNLISTED, // an old key of a forgotten device: delete it, disconnect
    AKA_BLE_LINK_PAIRED,   // trusted, a new pairing
    AKA_BLE_LINK_SECURED,  // trusted, a saved device is back
} aka_ble_verdict_t;

aka_ble_verdict_t aka_ble_policy_link(const aka_ble_bonds_t *list, const aka_ble_addr_t *peer,
                                      const aka_ble_link_t *link);

typedef enum {
    AKA_BLE_RECORD_KEY,       // an encryption key
    AKA_BLE_RECORD_PEER_DATA, // subscriptions and client features
    AKA_BLE_RECORD_ADDRESS,   // the address a device paired from
    AKA_BLE_RECORD_OWN,       // nothing about another device
} aka_ble_record_t;

// Whether NimBLE's record about `peer` is stored. `trusted` is the device on a
// connection that passed aka_ble_policy_link(), or NULL.
bool aka_ble_policy_store(aka_ble_record_t record, const aka_ble_addr_t *peer, bool authenticated,
                          const aka_ble_addr_t *trusted);

// Whether NimBLE may delete a record. It does so on a peer's word, for example
// when a device unsubscribes; our own deletions do not ask.
bool aka_ble_policy_delete(aka_ble_record_t record, const aka_ble_addr_t *peer,
                           const aka_ble_addr_t *trusted);

// Whether a full store makes room by forgetting the oldest device, `oldest`.
bool aka_ble_policy_evict(aka_ble_record_t record, const aka_ble_bonds_t *list,
                          aka_ble_addr_t *oldest);

// The list without the devices that have no keys.
aka_ble_bonds_t aka_ble_policy_with_keys(const aka_ble_bonds_t *list, const aka_ble_addr_t *keys,
                                         int count);
