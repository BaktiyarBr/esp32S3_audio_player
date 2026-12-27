// Runtime modes: one heavy stack at a time. A component adds a stack without any
// edit here, and lists aka_mode in its PRIV_REQUIRES:
//
//   static esp_err_t radio_start(void) { ... }
//   static esp_err_t radio_stop(void) { ... }
//   AKA_MODE_STACK("netclient:radio", radio_start, radio_stop,
//                  {.wifi = true, .psram_mb = 2, .internal_kb = 60});
//
// A stack that is not built in does not register and so does not exist.
//
// Who calls what. Switches run one after the other, never two at once.
//
//   start_fn  on the task that switches: the console task, or a task that lives
//             for one switch. At least AKA_MODE_STACK_BYTES of stack, priority 2,
//             core 0. The console's stack may be in PSRAM: do not DMA from it or
//             call esp_light_sleep_start() there. No time limit, and the switch
//             waits: start what takes long (association, discovery) in your own
//             task.
//   stop_fn   on a task of its own: AKA_MODE_STACK_BYTES of stack in internal
//             RAM, same priority and core. It has
//             AKA_MODE_STOP_TIMEOUT_MS. That task is made before start_fn, so
//             that it is there when RAM is short: a stack with a stop_fn holds
//             AKA_MODE_STACK_BYTES of internal RAM more while it runs.
//
// start_fn
//   - finds the local player paused (if it was playing) and its position saved.
//     A stack that wants the audio output or the decoder's memory calls
//     aka_player_stop().
//   - must not start sound by itself: it may run at boot. Sound starts only when
//     a user or a remote device asks for it.
//   - on failure releases everything it took and returns the reason
//     (ESP_ERR_NO_MEM becomes "ERR no memory"). stop_fn is not called; the old
//     stack is started again.
//
// Before stop_fn, the local player is paused. So the read of a byte source given
// to aka_player_play_src() must return by itself within a second or so, with
// nothing if need be: while it waits, no pause and no switch gets through, and
// the player's watchdog restarts the board after 10 s.
//
// stop_fn
//   - first silences its audio, then releases everything: tasks (ended, not only
//     asked to end), sockets, drivers, memory, the session.
//   - is done when it returns; an error is logged and the switch goes on.
//   - must end by itself. One that does not return in time is left running, not
//     deleted (it may hold locks or memory). The switch goes on, but until it
//     returns the stack cannot be started again, and no stack that needs wifi or
//     usb_otg can start if the left one needs the same.
//
// Neither may wait for the UI task or the event loop task in a way that waits
// back for them, and neither may wait for a mode switch: use
// aka_mode_request(), which only asks.
//
// Power-off does not call stop_fn: a stack that must save or flush then uses
// AKA_SHUTDOWN (aka_shutdown.h).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_MODE_LOCAL "local" // the default: the local player, Wi-Fi off
#define AKA_MODE_STOP_TIMEOUT_MS 5000
#define AKA_MODE_STACK_BYTES 6144

// What a stack takes while it runs. What is left out is not needed.
typedef struct {
    bool wifi;
    bool usb_otg;         // the one USB OTG port
    bool ble_ok;          // BLE may stay on beside this stack
    uint16_t psram_mb;    // checked against the free PSRAM before the start
    uint16_t internal_kb; // likewise, internal RAM (in all, not in one block)
} aka_mode_needs_t;

typedef esp_err_t (*aka_mode_fn)(void);

// Registry node; only AKA_MODE_STACK creates these.
typedef struct aka_mode_stack {
    const char *name;
    aka_mode_fn start; // NULL: nothing to do
    aka_mode_fn stop;  // likewise
    aka_mode_needs_t needs;
    bool stop_pending; // the manager's: stop_fn has not returned
    void *stop_task;   // the manager's: the task that will call it
    struct aka_mode_stack *next;
} aka_mode_stack_t;

void aka_mode_register(aka_mode_stack_t *stack);

#define AKA_MODE_STACK_NODE(id_, name_, start_fn_, stop_fn_, ...)                    \
    static aka_mode_stack_t aka_mode_node_##id_ = {                                  \
        .name = (name_), .start = (start_fn_), .stop = (stop_fn_),                   \
        .needs = __VA_ARGS__};                                                       \
    __attribute__((constructor)) static void aka_mode_register_node_##id_(void)      \
    {                                                                                \
        aka_mode_register(&aka_mode_node_##id_);                                     \
    }                                                                                \
    _Static_assert(sizeof(name_) > 1 && sizeof(name_) <= AKA_EVENT_NAME_LEN,         \
                   "a mode name has 1 to 31 characters")
#define AKA_MODE_STACK_ID(id_, name_, start_fn_, stop_fn_, ...) \
    AKA_MODE_STACK_NODE(id_, name_, start_fn_, stop_fn_, __VA_ARGS__)

// `name` is a string literal: "airplay", "netclient:mpd", "usb_dac",
// "usb_storage", "setup". The last argument is an aka_mode_needs_t initializer,
// "{0}" for a stack that needs nothing.
#define AKA_MODE_STACK(name_, start_fn_, stop_fn_, ...) \
    AKA_MODE_STACK_ID(__COUNTER__, name_, start_fn_, stop_fn_, __VA_ARGS__)

// Asks for a switch and returns at once; from any task, start_fn and stop_fn
// included. The switch logs its result, stores the mode and posts
// AKA_EVENT_MODE_CHANGED; a failure is also shown on the display. Of several
// modes asked for while a switch is under way, only the last one is taken up.
// ESP_ERR_NOT_FOUND: no such mode. ESP_ERR_NO_MEM: no memory to ask.
esp_err_t aka_mode_request(const char *name);

// The name of the mode that is on; during a switch still the old one.
const char *aka_mode_current(void);

// Whether BLE may be on beside that mode (`ble_ok`). Ask again on
// AKA_EVENT_MODE_CHANGED.
bool aka_mode_ble_ok(void);
