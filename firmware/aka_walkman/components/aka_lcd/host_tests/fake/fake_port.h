// The hardware of the display for host tests: records every transfer, keeps a
// clock that only the test moves, and fails or sleeps on request.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_lcd_port.h"

#define FAKE_LOG_TRANSFERS 64
#define FAKE_CONSOLE_BYTES 8192

typedef struct {
    bool is_data;
    size_t size;
    uint8_t bytes[504];
} fake_transfer_t;

typedef struct {
    esp_err_t send_result; // what every transfer returns
    unsigned send_delay_us; // real time each transfer takes
    int64_t now_us;
    uint32_t bl_duty;
    int transfers; // all of them; the first FAKE_LOG_TRANSFERS are kept
    int locks;
    int unlocks;
    bool locked;
    char console[FAKE_CONSOLE_BYTES + 1];
    size_t console_size;
    fake_transfer_t log[FAKE_LOG_TRANSFERS];
} fake_port_t;

extern fake_port_t fake;

// Forgets what happened and lets transfers succeed at once. The clock goes on.
void fake_port_reset(void);
// Framebuffer bytes in the kept transfers.
size_t fake_port_data_bytes(void);
