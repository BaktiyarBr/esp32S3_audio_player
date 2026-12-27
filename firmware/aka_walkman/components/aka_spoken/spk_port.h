// What the component needs from the system: spk_port.c on the board, a fake in
// the host tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SPK_LOCK_STATE, // the engine; held across calls to the player
    SPK_LOCK_TOLD,  // what the player task says; never held across anything
    SPK_LOCK_VIEW,  // what the screens read; never held across anything
    SPK_LOCK_KEYS,  // how MX2/MX3 are held: the event loop must never wait
                    // here, so that it sees a press before the UI acts on it
    SPK_LOCK_COUNT,
} spk_lock_t;

void spk_port_lock(spk_lock_t lock);
void spk_port_unlock(spk_lock_t lock);
void *spk_port_alloc(size_t bytes); // PSRAM, NULL if there is none left
void spk_port_free(void *memory);
int64_t spk_port_now_us(void);
