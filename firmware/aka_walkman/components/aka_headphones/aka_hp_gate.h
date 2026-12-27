// The one place that keeps a plug nobody has looked at quiet. From every
// power-up of the DAC (also out of the standby of aka_hp_standby.c) its level
// registers take no more than gain low and -30 dB, whoever writes them and
// whenever, until aka_hp_gate_lift().
#pragma once

#include <stdint.h>

// Port lock held: what of `value` may go into register `reg` now. Sees every
// register write of the driver.
uint8_t aka_hp_gate_value(uint32_t reg, uint8_t value);
// The plug in the jack was just measured, or is proven to be the one that was:
// the volume in force goes on the DAC and gain writes count again. The gain
// stays low until it is set. Refused while a caller that gave up waiting for a
// wake may have sound running.
void aka_hp_gate_lift(void);
