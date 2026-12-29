// Bluetooth LE: the NimBLE stack on demand, pairing with a passkey, the list of
// paired devices and the firmware update service (docs/ble.md).
//
// Whether Bluetooth is on is the setting `bluetooth`, off until the user turns
// it on. The stack uses no memory while it is off. A screen follows it through
// AKA_BLE_EVENT on the default event loop.
//
// Every function here may be called from any task except the audio feed task,
// the player task and the event loop task, unless it says otherwise.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event_base.h"

#define AKA_BLE_DEVICE_NAME "aka_walkman"
#define AKA_BLE_BONDS_MAX 8
#define AKA_BLE_ADDR_BYTES 6
#define AKA_BLE_ADDR_TEXT_BYTES 18 // "AA:BB:CC:DD:EE:FF" and the terminator
#define AKA_BLE_SETTING "bluetooth"
#define AKA_BLE_NO_PASSKEY UINT32_MAX

// A paired device's identity address, least significant byte first.
typedef struct {
    uint8_t type; // 0 public, 1 random
    uint8_t val[AKA_BLE_ADDR_BYTES];
} aka_ble_addr_t;

void aka_ble_addr_format(const aka_ble_addr_t *addr, char out[AKA_BLE_ADDR_TEXT_BYTES]);

typedef enum {
    AKA_BLE_OFF,
    AKA_BLE_VISIBLE, // on and advertising
    AKA_BLE_CONNECTED,
} aka_ble_state_t;

ESP_EVENT_DECLARE_BASE(AKA_BLE_EVENT);

typedef enum {
    AKA_BLE_EVENT_STATE,         // aka_ble_state() or aka_ble_enabled() changed
    AKA_BLE_EVENT_PASSKEY,       // show aka_ble_passkey() to the user
    AKA_BLE_EVENT_PAIRING_ENDED, // aka_ble_event_pairing_t
    AKA_BLE_EVENT_BONDS,         // the list of paired devices changed
    AKA_BLE_EVENT_UPDATE,        // aka_ble_event_update_t
    AKA_BLE_EVENT_START_FAILED,  // Bluetooth could not be turned on
} aka_ble_event_id_t;

typedef struct {
    bool paired; // else it failed
} aka_ble_event_pairing_t;

typedef enum {
    AKA_BLE_UPDATE_RECEIVING,
    AKA_BLE_UPDATE_INSTALLING,
    AKA_BLE_UPDATE_RESTARTING,
    AKA_BLE_UPDATE_FAILED, // also aborted and timed out
} aka_ble_update_step_t;

typedef struct {
    aka_ble_update_step_t step;
    int percent; // of the step
} aka_ble_event_update_t;

// The setting: what the user wants.
bool aka_ble_enabled(void);
// Stores the setting and starts or stops the stack in the background. Does not
// wait, so any task may call it, the UI task included.
esp_err_t aka_ble_enable(bool on);
// The same, and waits for the result. ESP_ERR_NO_MEM: not enough internal RAM,
// Bluetooth stays off. ESP_ERR_INVALID_STATE: an update is being installed.
esp_err_t aka_ble_set(bool on);

// What the stack is doing. Any task.
aka_ble_state_t aka_ble_state(void);
// The passkey to show while a pairing waits for it, else AKA_BLE_NO_PASSKEY.
// Any task.
uint32_t aka_ble_passkey(void);
// The user refuses the pairing that is waiting. Does not wait. Any task.
void aka_ble_reject_pairing(void);

// The paired devices, oldest first; returns how many of them fit into `out`.
int aka_ble_bonds(aka_ble_addr_t *out, int max);
// ESP_ERR_NOT_FOUND: not paired. Works while Bluetooth is off.
esp_err_t aka_ble_forget(const aka_ble_addr_t *addr);
esp_err_t aka_ble_forget_all(void);
