// The linker wraps of aka_airplay (aka_ap_wrap.c).
#pragma once

// The player's volume is `present` (or is about to be set to it), and its user
// had it at `own`. While `present` is the louder, a sender made it so: it is not
// saved, and a local file does not start with it.
void aka_ap_wrap_volume(int present, int own);
