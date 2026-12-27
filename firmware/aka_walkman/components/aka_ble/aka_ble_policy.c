#include <string.h>

#include "aka_ble_policy.h"

bool aka_ble_addr_is_nobody(const aka_ble_addr_t *addr)
{
    static const uint8_t zero[AKA_BLE_ADDR_BYTES];
    return memcmp(addr->val, zero, sizeof(zero)) == 0;
}

aka_ble_verdict_t aka_ble_policy_link(const aka_ble_bonds_t *list, const aka_ble_addr_t *peer,
                                      const aka_ble_link_t *link)
{
    if (!link->succeeded || !link->encrypted || !link->authenticated ||
        aka_ble_addr_is_nobody(peer)) {
        return AKA_BLE_LINK_REFUSED;
    }
    if (link->pairing) {
        return AKA_BLE_LINK_PAIRED;
    }
    return aka_ble_bonds_find(list, peer) >= 0 ? AKA_BLE_LINK_SECURED : AKA_BLE_LINK_UNLISTED;
}

bool aka_ble_policy_store(aka_ble_record_t record, const aka_ble_addr_t *peer,
                          bool authenticated, const aka_ble_addr_t *trusted)
{
    switch (record) {
    case AKA_BLE_RECORD_KEY:
        return authenticated && !aka_ble_addr_is_nobody(peer);
    case AKA_BLE_RECORD_PEER_DATA:
        return trusted != NULL && aka_ble_addr_equal(peer, trusted);
    case AKA_BLE_RECORD_OWN:
        return true;
    case AKA_BLE_RECORD_ADDRESS: // only NimBLE's own unpair reads it; not used
    default:
        return false;
    }
}

bool aka_ble_policy_delete(aka_ble_record_t record, const aka_ble_addr_t *peer,
                           const aka_ble_addr_t *trusted)
{
    return record == AKA_BLE_RECORD_OWN ||
           (trusted != NULL && aka_ble_addr_equal(peer, trusted));
}

bool aka_ble_policy_evict(aka_ble_record_t record, const aka_ble_bonds_t *list,
                          aka_ble_addr_t *oldest)
{
    if (record != AKA_BLE_RECORD_KEY || list->count == 0) {
        return false;
    }
    *oldest = list->addr[0];
    return true;
}

aka_ble_bonds_t aka_ble_policy_with_keys(const aka_ble_bonds_t *list, const aka_ble_addr_t *keys,
                                         int count)
{
    aka_ble_bonds_t out = {0};
    for (int i = 0; i < list->count; i++) {
        for (int k = 0; k < count; k++) {
            if (aka_ble_addr_equal(&list->addr[i], &keys[k])) {
                out.addr[out.count++] = list->addr[i];
                break;
            }
        }
    }
    return out;
}
