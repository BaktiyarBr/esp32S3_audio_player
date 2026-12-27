// The task between the USB side and the audio engine: it moves the sound,
// applies the host's volume and mute, and reports what is going on.
#pragma once

#include <stdint.h>

#include "aka_uac_stream.h"
#include "esp_err.h"

// The sound card is on: memory, task and USB. Call once until stop().
esp_err_t aka_uac_feeder_start(bool windows_feedback);
// Silences the stream, disconnects, and frees everything. ESP_ERR_TIMEOUT: a
// task did not answer; what it uses stays.
esp_err_t aka_uac_feeder_stop(void);
// The counters of the running mode, or of the last one. Any task.
aka_uac_stats_t aka_uac_feeder_stats(void);
// The player's volume changed elsewhere: it is the loudest the host gets.
void aka_uac_feeder_volume_changed(void);
