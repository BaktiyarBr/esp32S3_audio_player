// Between the files of aka_ams_ancs.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_ams.h"
#include "aka_ancs.h"
#include "aka_phone_gatt.h"
#include "aka_session.h"
#include "esp_err.h"

#define AKA_PHONE_SETTING "ams" // AMS and ANCS on or off
#define AKA_PHONE_WAITING_MAX 8 // notifications not asked about yet
#define AKA_PHONE_APPS 4        // app names remembered
#define AKA_PHONE_PACKET_BYTES 256 // the preferred MTU of aka_ble

typedef struct {
    char id[AKA_ANCS_APP_ID_BYTES];
    char name[AKA_ANCS_APP_NAME_BYTES];
} aka_phone_app_t;

typedef enum {
    AKA_PHONE_ASK_NOTHING,
    AKA_PHONE_ASK_NOTIFICATION,
    AKA_PHONE_ASK_APP,
} aka_phone_ask_t;

typedef struct {
    aka_ancs_event_t waiting[AKA_PHONE_WAITING_MAX]; // oldest first
    int count;
    aka_phone_ask_t asking;
    aka_ancs_event_t current;
    aka_ancs_response_t response;
    aka_ancs_notification_t notification;
    aka_phone_app_t apps[AKA_PHONE_APPS];
    int next_app; // the entry that is replaced next
} aka_phone_notify_t;

// All that exists while AMS and ANCS are on. In PSRAM, the host task only.
typedef struct {
    aka_phone_gatt_t gatt;
    aka_ams_state_t ams;
    uint32_t offered; // remote commands, bit n for command n
    aka_session_info_t info;
    aka_phone_notify_t notify;
    uint8_t packet[AKA_PHONE_PACKET_BYTES]; // the notification being read
} aka_phone_t;

// ---- the session and the switch (aka_phone.c), any task ----

void aka_phone_publish(const aka_session_info_t *info);
bool aka_phone_enabled(void);
esp_err_t aka_phone_enable(bool on);
// Whether `ams` was added to aka_ble's `ble` command (aka_phone_console.c).
bool aka_phone_console_hooked(void);
// Makes the phone the active session.
esp_err_t aka_phone_show(void);

// ---- the connection (aka_phone_link.c) ----

// Whether the host task has ever run through here (aka_phone_gate.c).
bool aka_phone_link_hooked(void);
// Once, at boot.
esp_err_t aka_phone_link_init(void);
// Brings the host task in line with the switch; with `wait` it is done on
// return. Any task.
void aka_phone_link_apply(bool wait);
// A remote command, `times` times. Any task.
esp_err_t aka_phone_link_command(aka_ams_command_t command, int times);
// The timer for a request that gets no answer. Host task.
void aka_phone_link_deadline(bool running);

// ---- AMS (aka_phone_ams.c), host task ----

void aka_phone_ams_start(aka_phone_t *phone);
void aka_phone_ams_notified(aka_phone_t *phone, uint16_t handle, const uint8_t *data,
                            size_t length);
// Publishes what is known, with the position of now.
void aka_phone_ams_publish(aka_phone_t *phone);

// ---- ANCS (aka_phone_ancs.c), host task ----

void aka_phone_ancs_start(aka_phone_t *phone);
void aka_phone_ancs_notified(aka_phone_t *phone, uint16_t handle, const uint8_t *data,
                             size_t length);
// The control point refused a request, or no answer came.
void aka_phone_ancs_failed(aka_phone_t *phone);
