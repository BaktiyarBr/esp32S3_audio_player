// The notice on the screen, "phone_alert", and the main menu's "phone".
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_PHONE_ALERT_MS 5000
#define AKA_PHONE_ALERT_APP_BYTES 48
#define AKA_PHONE_ALERT_HEADING_BYTES 96
#define AKA_PHONE_ALERT_BODY_BYTES 192

// Shows a notice for AKA_PHONE_ALERT_MS over what is on the screen; a newer one
// takes its place and the time starts again. An `urgent` one (a ringing phone)
// is not replaced by one that is not: the latest of those follows it. `app` and
// `body` may be "". The NimBLE host task only: the first call makes the memory.
void aka_phone_alert_show(const char *app, const char *heading, const char *body,
                          bool urgent);
// The time is up. Any task.
void aka_phone_alert_expired(void);

// ---- the port (aka_phone.c, faked by the host tests) ----

void aka_phone_alert_port_lock(void);
void aka_phone_alert_port_unlock(void);
// Zeroed memory that is kept for good, or NULL.
void *aka_phone_alert_port_alloc(size_t size);
// (Re)starts the time after which aka_phone_alert_expired() is called.
void aka_phone_alert_port_start(unsigned ms);
