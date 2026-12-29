// The UI on the host: its port with a fake clock and queue, on top of the real
// display driver with its fake port.
#pragma once

#include "aka_lcd_priv.h"
#include "aka_ui_priv.h"

#define FAKE_QUEUE_LENGTH 32

typedef struct {
    aka_ui_t ui;
    aka_ui_msg_t queue[FAKE_QUEUE_LENGTH];
    int queued;
    uint32_t now_ms;
    int battery_percent;
    bool charging;
} fake_ui_t;

extern fake_ui_t fake_ui;

// A started display and UI on the home screen, drawn once.
void fake_ui_start(void);
// Handles the queued messages and draws, as the UI task does.
void fake_ui_pump(void);
// Moves the clock, waking for every deadline as the task would.
void fake_ui_advance(uint32_t ms);
// Queues a key event and handles it.
void fake_ui_key(aka_key_id_t key, aka_key_action_t action, int value);

// The display's framebuffer as `lcd dump` prints it: 48 lines of 84.
#define FAKE_DUMP_BYTES (AKA_LCD_HEIGHT * (AKA_LCD_WIDTH + 1) + 1)
void fake_ui_dump(char dump[FAKE_DUMP_BYTES]);
// Pixels that are on in [x0, x1) x [y0, y1).
int fake_ui_pixels(int x0, int y0, int x1, int y1);
// Fails unless the display shows tests/golden/<name>. On a mismatch the actual
// picture is written to <name>.actual in the working directory.
void fake_ui_assert_golden(const char *name);
// Fails if more than `allowed` pixels differ from tests/golden/<name>, as for a
// picture made with the mock-up (tests/golden/look/). On a failure the actual
// picture is written to the working directory.
void fake_ui_assert_close(const char *name, int allowed);
