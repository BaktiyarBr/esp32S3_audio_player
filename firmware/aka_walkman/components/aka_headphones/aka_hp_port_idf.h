// What the task has to tell the board side of the port.
#pragma once

// Playback was started, stopped or paused: a pause of ours is not to be undone
// any more. (Our own pause comes through here too, before it is noted.)
// From any task.
void aka_hp_port_user_moved(void);
