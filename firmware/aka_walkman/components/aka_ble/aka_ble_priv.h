// Between the files of aka_ble.
#pragma once

#include <stddef.h>

#include "aka_ble.h"
#include "aka_ble_bonds.h"
#include "aka_ble_dfu.h"
#include "host/ble_uuid.h"

#define AKA_BLE_TAG "ble"
#define AKA_BLE_NO_CONNECTION 0xFFFF

// ---- the paired devices, kept as settings (aka_ble_store.c), any task ----

aka_ble_bonds_t aka_ble_store_bonds(void);
// A new pairing: `addr` becomes the newest entry. `evicted` gets the oldest if
// the list was full, and `did_evict` says so.
void aka_ble_store_paired(const aka_ble_addr_t *addr, aka_ble_addr_t *evicted,
                          bool *did_evict);
// ESP_ERR_NOT_FOUND: not in the list.
esp_err_t aka_ble_store_remove(const aka_ble_addr_t *addr);
esp_err_t aka_ble_store_clear(void);
// The device that was connected last; false before there was one.
bool aka_ble_store_last(aka_ble_addr_t *addr);
void aka_ble_store_set_last(const aka_ble_addr_t *addr);

// ---- the NimBLE stack (aka_ble_stack.c), the control task only ----

// Returns once the stack advertises. On an error everything is released.
esp_err_t aka_ble_stack_start(void);
// Returns once every byte of the stack is released.
void aka_ble_stack_stop(void);
// Devices left the list: drops their keys and ends a connection with one.
void aka_ble_stack_list_changed(void);
// Ends the pairing that waits for its passkey.
void aka_ble_stack_reject(void);
// Whether this connection may use the update service: its device is saved, or
// it is pairing with the passkey on the screen. Host task only. NimBLE checks
// encryption and the passkey itself; this also shuts out a device that was
// forgotten a moment ago and is still connected.
bool aka_ble_stack_allows(uint16_t connection);

// ---- the update service (aka_ble_gatt.c) ----

// Registers the service; a NimBLE error code. Before the host task runs.
int aka_ble_gatt_register(void);
const ble_uuid128_t *aka_ble_gatt_service_uuid(void);
// Before the host task runs; false without memory.
bool aka_ble_gatt_started(void);
// In the host task.
void aka_ble_gatt_connected(uint16_t connection);
void aka_ble_gatt_disconnected(void);
// The host task has ended: discards what there is.
void aka_ble_gatt_stopped(void);
// Sends a status and keeps it for reading. Any task.
void aka_ble_gatt_notify(const aka_ble_dfu_status_t *status);
// The installer is done with the image. Any task.
void aka_ble_gatt_install_finished(void);

// ---- the installer (aka_ble_install.c) ----

// Whether an image of this kind would be installed.
aka_ble_dfu_code_t aka_ble_install_check(const aka_ble_dfu_start_t *start);
// Keeps installs from starting while the stack goes down. False if one is
// running; else call aka_ble_install_allow() once the stack is down.
bool aka_ble_install_block(void);
void aka_ble_install_allow(void);
// Checks and installs `image` in a task of its own, which restarts the player
// after a success. The image must stay until aka_ble_gatt_install_finished().
esp_err_t aka_ble_install_start(const uint8_t *image, const aka_ble_dfu_start_t *start);

// ---- events (aka_ble_control.c), any task ----

void aka_ble_post(aka_ble_event_id_t id, const void *data, size_t size);
void aka_ble_post_update(aka_ble_update_step_t step, int percent);
void aka_ble_set_state(aka_ble_state_t state);
void aka_ble_set_passkey(uint32_t passkey); // AKA_BLE_NO_PASSKEY: none waits
