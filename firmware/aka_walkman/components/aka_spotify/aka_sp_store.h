// What the receiver keeps in NVS, through aka_settings. Writing happens in a
// short-lived task with its stack in internal RAM, so every call may come from a
// task whose stack is in PSRAM.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_sp_blob.h"

// The id the app knows this player by. Made up once and kept.
void aka_sp_store_device_id(char out[AKA_SP_DEVICE_ID_CHARS + 1]);
// The login that is kept; false if there is none.
bool aka_sp_store_load(aka_sp_creds_t *creds);
// Keeps a login; NULL forgets it.
void aka_sp_store_save(const aka_sp_creds_t *creds);
// The developer application's key that the user set; false without one.
bool aka_sp_store_app_key(char *id, size_t id_size, char *secret, size_t secret_size);
// The user's own volume while the mode is on, -1 otherwise.
int aka_sp_store_volume(void);
void aka_sp_store_set_volume(int level);
