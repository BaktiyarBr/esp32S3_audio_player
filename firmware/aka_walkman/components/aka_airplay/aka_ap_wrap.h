// The linker wraps of aka_airplay (aka_ap_wrap.c).
#pragma once

// Before the player is set to `set` for a sender, where its user had it at
// `user`: a saved volume is never the louder one.
void aka_ap_wrap_sender_volume(int set, int user);

// The player is back at a volume of its own.
void aka_ap_wrap_sender_volume_gone(void);
