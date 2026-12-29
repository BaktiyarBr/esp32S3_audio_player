// The host task's side of aka_phone_gate.c. Host task only. The other side,
// aka_phone_link_*(), is in aka_phone_priv.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_PHONE_COMMANDS_MAX 16 // remote commands on their way

typedef void (*aka_phone_gate_apply_fn)(void);
typedef void (*aka_phone_gate_command_fn)(uint8_t command);

// From now on the other tasks' calls arrive here.
void aka_phone_gate_open(aka_phone_gate_apply_fn apply, aka_phone_gate_command_fn command);
// Nothing arrives any more.
void aka_phone_gate_close(void);
// Whether remote commands can be sent, and which the iPhone offers.
void aka_phone_gate_ready(bool ready, uint32_t offered);
