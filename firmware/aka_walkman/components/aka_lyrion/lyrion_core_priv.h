// Shared by lyrion_core.c (what arrives) and lyrion_report.c (what the server
// and the screens are told).
#pragma once

#include "lyrion_core.h"

#define LYRION_TAG "lyrion"
#define LYRION_SOURCE "lyrion" // of the session
#define LYRION_IDLE_TITLE "Lyrion"

// A STAT with the state of the stream and the decoder.
void lyrion_report_stat(lyrion_core_t *core, const char *event, uint32_t server_stamp);
// Publishes core->info with the state and position of now.
void lyrion_report_publish(lyrion_core_t *core);
// What happened since the last call: headers, decoder, what is heard.
void lyrion_report_progress(lyrion_core_t *core);
// Starts the decoder once the stream holds enough and nothing else is waited for.
void lyrion_core_try_decode(lyrion_core_t *core);
