#include <stdio.h>
#include <string.h>

#include "aka_ble_bonds.h"

#define ENTRY_CHARS (AKA_BLE_BOND_TEXT_BYTES - 1)

bool aka_ble_addr_equal(const aka_ble_addr_t *a, const aka_ble_addr_t *b)
{
    return a->type == b->type && memcmp(a->val, b->val, sizeof(a->val)) == 0;
}

int aka_ble_bonds_find(const aka_ble_bonds_t *bonds, const aka_ble_addr_t *addr)
{
    for (int i = 0; i < bonds->count; i++) {
        if (aka_ble_addr_equal(&bonds->addr[i], addr)) {
            return i;
        }
    }
    return -1;
}

static aka_ble_bonds_t without(aka_ble_bonds_t bonds, int index)
{
    aka_ble_bonds_t out = {0};
    for (int i = 0; i < bonds.count; i++) {
        if (i != index) {
            out.addr[out.count++] = bonds.addr[i];
        }
    }
    return out;
}

aka_ble_bonds_t aka_ble_bonds_remove(aka_ble_bonds_t bonds, const aka_ble_addr_t *addr)
{
    const int index = aka_ble_bonds_find(&bonds, addr);
    return index < 0 ? bonds : without(bonds, index);
}

aka_ble_bonds_t aka_ble_bonds_add(aka_ble_bonds_t bonds, const aka_ble_addr_t *addr,
                                  aka_ble_addr_t *evicted, bool *did_evict)
{
    aka_ble_bonds_t out = aka_ble_bonds_remove(bonds, addr);
    const bool full = out.count >= AKA_BLE_BONDS_MAX;
    if (did_evict != NULL) {
        *did_evict = full;
    }
    if (full) {
        if (evicted != NULL) {
            *evicted = out.addr[0];
        }
        out = without(out, 0);
    }
    out.addr[out.count++] = *addr;
    return out;
}

void aka_ble_addr_format(const aka_ble_addr_t *addr, char out[AKA_BLE_ADDR_TEXT_BYTES])
{
    snprintf(out, AKA_BLE_ADDR_TEXT_BYTES, "%02X:%02X:%02X:%02X:%02X:%02X", addr->val[5],
             addr->val[4], addr->val[3], addr->val[2], addr->val[1], addr->val[0]);
}

void aka_ble_bond_format(const aka_ble_addr_t *addr, char out[AKA_BLE_BOND_TEXT_BYTES])
{
    snprintf(out, AKA_BLE_BOND_TEXT_BYTES, "%u%02x%02x%02x%02x%02x%02x", addr->type != 0 ? 1u : 0u,
             addr->val[5], addr->val[4], addr->val[3], addr->val[2], addr->val[1], addr->val[0]);
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// `text` holds at least ENTRY_CHARS characters.
static bool parse_entry(const char *text, aka_ble_addr_t *out)
{
    if (text[0] != '0' && text[0] != '1') {
        return false;
    }
    aka_ble_addr_t addr = {.type = (uint8_t)(text[0] - '0')};
    for (int i = 0; i < AKA_BLE_ADDR_BYTES; i++) {
        const int high = hex_digit(text[1 + 2 * i]);
        const int low = hex_digit(text[2 + 2 * i]);
        if (high < 0 || low < 0) {
            return false;
        }
        addr.val[AKA_BLE_ADDR_BYTES - 1 - i] = (uint8_t)(high << 4 | low);
    }
    *out = addr;
    return true;
}

bool aka_ble_bond_parse(const char *text, aka_ble_addr_t *out)
{
    return strlen(text) == ENTRY_CHARS && parse_entry(text, out);
}

void aka_ble_bonds_format(const aka_ble_bonds_t *bonds, char out[AKA_BLE_BONDS_TEXT_BYTES])
{
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < bonds->count && i < AKA_BLE_BONDS_MAX; i++) {
        if (i > 0) {
            out[used++] = ',';
        }
        aka_ble_bond_format(&bonds->addr[i], out + used);
        used += ENTRY_CHARS;
    }
}

aka_ble_bonds_t aka_ble_bonds_parse(const char *text)
{
    aka_ble_bonds_t bonds = {0};
    while (*text != '\0' && bonds.count < AKA_BLE_BONDS_MAX) {
        const size_t length = strcspn(text, ",");
        aka_ble_addr_t addr;
        if (length == ENTRY_CHARS && parse_entry(text, &addr) &&
            aka_ble_bonds_find(&bonds, &addr) < 0) {
            bonds.addr[bonds.count++] = addr;
        }
        text += length;
        text += *text == ',' ? 1 : 0;
    }
    return bonds;
}
