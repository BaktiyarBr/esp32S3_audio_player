// The GATT client: finds the iPhone's characteristics and sends one write at a
// time. Everything here runs in the NimBLE host task.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    AKA_PHONE_AMS_COMMAND,
    AKA_PHONE_AMS_UPDATE,
    AKA_PHONE_ANCS_SOURCE,
    AKA_PHONE_ANCS_CONTROL,
    AKA_PHONE_ANCS_DATA,
    AKA_PHONE_SERVICE_CHANGED,
    AKA_PHONE_CHR_COUNT,
} aka_phone_chr_id_t;

// Handles of a characteristic; 0 for what the iPhone does not have.
typedef struct {
    uint16_t value;
    uint16_t config; // the descriptor that subscribes
} aka_phone_chr_t;

#define AKA_PHONE_WRITE_BYTES 72
#define AKA_PHONE_WRITES_MAX 20

typedef enum {
    AKA_PHONE_WRITE_SUBSCRIBE,
    AKA_PHONE_WRITE_ENTITY,  // which attributes of the AMS are wanted
    AKA_PHONE_WRITE_REQUEST, // to the ANCS control point
    AKA_PHONE_WRITE_COMMAND, // to the AMS remote command
} aka_phone_write_tag_t;

typedef struct {
    uint16_t handle;
    uint8_t tag;
    uint8_t length;
    uint8_t data[AKA_PHONE_WRITE_BYTES];
} aka_phone_write_t;

typedef struct {
    aka_phone_chr_t chr[AKA_PHONE_CHR_COUNT];
    int service;          // the one being discovered
    uint16_t start, end;  // its handles
    aka_phone_write_t writes[AKA_PHONE_WRITES_MAX]; // a ring
    int first, count;
    bool busy;            // the first write is on its way
    uint32_t generation;  // answers of an older one are ignored
} aka_phone_gatt_t;

// Discovers everything on `connection`, then calls aka_phone_discovered().
void aka_phone_gatt_discover(aka_phone_gatt_t *gatt, uint16_t connection);
// False if the queue is full or `length` too long.
bool aka_phone_gatt_write(uint16_t handle, aka_phone_write_tag_t tag, const void *data,
                          size_t length);
// Forgets everything; answers still on the way are ignored.
void aka_phone_gatt_reset(aka_phone_gatt_t *gatt);

// ---- called by aka_phone_gatt.c ----

// The context's part, or NULL while there is none.
aka_phone_gatt_t *aka_phone_gatt_state(void);
uint16_t aka_phone_connection(void);
void aka_phone_discovered(void);
// A write was answered: `status` is 0 or a NimBLE error.
void aka_phone_written(aka_phone_write_tag_t tag, int status);
