// What the two tasks of the scrobbler share on the board: the queue with its
// lock, the settings, the clock, and the way from one task to the other.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_scrobble_api.h"
#include "aka_scrobble_flush.h"
#include "aka_scrobble_queue.h"

#define AKA_SCROBBLE_FILE "/sdcard/.aka/scrobble.queue"
#define AKA_SCROBBLE_TICK_MS 10000 // how often the network task looks

// Makes the lock, the buffer and the queue.
esp_err_t aka_scrobble_store_init(void);
// Take aka_scrobble_port_lock() around every use.
aka_scrobble_queue_t *aka_scrobble_store_queue(void);
// Entries waiting, read from the card if need be; 0 without one.
uint32_t aka_scrobble_store_count(void);
// The settings as they are now.
void aka_scrobble_store_config(aka_scrobble_config_t *config);
bool aka_scrobble_store_fast(void); // `scrobble_fast`, tests
aka_scrobble_clock_t aka_scrobble_store_clock(void);
// Seconds since 1970, or 0 while the clock is not set.
int64_t aka_scrobble_store_unix_now(void);

typedef enum {
    AKA_SCROBBLE_NET_TRIGGER = 1u << 0,  // something new to send
    AKA_SCROBBLE_NET_FLUSH = 1u << 1,    // `scrobble flush`
    AKA_SCROBBLE_NET_FORGIVE = 1u << 2,  // new tokens: no more waiting
    AKA_SCROBBLE_NET_PLAYING = 1u << 3,  // a new track plays: tell the services
    AKA_SCROBBLE_NET_TICK = 1u << 4,
} aka_scrobble_net_bits_t;

esp_err_t aka_scrobble_net_init(void);
void aka_scrobble_net_notify(uint32_t bits);
// The track that the next "now playing" is about.
void aka_scrobble_net_playing(const aka_scrobble_entry_t *entry);
