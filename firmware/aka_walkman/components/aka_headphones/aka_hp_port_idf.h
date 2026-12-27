// What the task has to tell the board side of the port.
#pragma once

// Playback was started or stopped: a pause of ours is not to be undone any more.
// From any task.
void aka_hp_port_user_moved(void);
