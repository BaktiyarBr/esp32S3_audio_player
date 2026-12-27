// Parts of aka_mode that only this component and its tests use. The switching
// (aka_mode_core.c) and the console command are plain C, tested on the host;
// the board side is aka_mode_port.c.
#pragma once

#include <stddef.h>

#include "aka_mode.h"

#define AKA_MODE_TAG "mode"

typedef enum {
    AKA_MODE_OK,
    AKA_MODE_UNKNOWN,
    AKA_MODE_NO_MEMORY,
    AKA_MODE_USB_BUSY,
    AKA_MODE_WIFI_BUSY,
    AKA_MODE_STUCK, // its own stop_fn has not returned yet
    AKA_MODE_START_FAILED,
} aka_mode_result_t;

// NULL for an unknown name.
aka_mode_stack_t *aka_mode_find(const char *name);
// By name: the first one for NULL, NULL after the last.
const aka_mode_stack_t *aka_mode_next(const aka_mode_stack_t *stack);

// The text of an "ERR <reason>" line.
const char *aka_mode_reason(aka_mode_result_t result);

// Switches, and waits for it. Not from the UI, event loop or player task.
aka_mode_result_t aka_mode_set(const char *name);
// The same for a stack that need not be registered (`mode test-cycle`); it is
// not stored as the last mode.
aka_mode_result_t aka_mode_switch(aka_mode_stack_t *next, bool remember);

// The mode to start at boot for the settings `boot_mode` and `last_mode`;
// "local" for what does not exist.
const char *aka_mode_boot_target(const char *boot_mode, const char *last_mode);

// What aka_mode_request() asked for, for the one task that takes it up. A later
// request replaces one that has not been taken. True: no such task runs, the
// caller has to start it.
bool aka_mode_ask(aka_mode_stack_t *next);
// NULL: nothing is asked for, and the task has to end.
aka_mode_stack_t *aka_mode_take(void);
// The task could not be started: what was asked for is dropped, and returned. It
// is another one than the caller's if a request came in between.
aka_mode_stack_t *aka_mode_ask_failed(void);

// Host tests: "local" is on and nothing is stuck.
void aka_mode_reset(void);

// ---------------- port ----------------

// One switch at a time.
void aka_mode_port_lock(void);
void aka_mode_port_unlock(void);

uint32_t aka_mode_port_now_ms(void);
size_t aka_mode_port_free_psram(void);
size_t aka_mode_port_free_internal(void);

// Pauses the local player with its fade-out and saves the position, if it
// plays. Returns when both are done.
void aka_mode_port_pause_player(void);

// A few instructions that no other task gets between.
void aka_mode_port_enter(void);
void aka_mode_port_exit(void);

// Makes the task that will run stack->stop, or gives it up unused. false: no
// memory for it.
bool aka_mode_port_prepare_stop(aka_mode_stack_t *stack);
void aka_mode_port_discard_stop(aka_mode_stack_t *stack);

// Runs stack->stop on that task and waits at most `timeout_ms`. false: it has not returned;
// stack->stop_pending stays true until it does.
bool aka_mode_port_stop(aka_mode_stack_t *stack, uint32_t timeout_ms);

// What a stopped stack left to the system to free has been freed.
void aka_mode_port_settle(void);

// The built-in stack of `mode test-cycle`: it takes and gives back some memory.
// Not registered, so not listed and not to be set.
aka_mode_stack_t *aka_mode_port_dummy(void);

// The mode that is on now is to be stored as the last one.
void aka_mode_port_store(const char *name);
// AKA_EVENT_MODE_CHANGED.
void aka_mode_port_changed(const char *old_name, const char *new_name);
