// What the now-playing screen reaches on the host: the session, the volume, the
// battery, the queue, the tags of a file, the band levels and its own port.
#pragma once

#include "aka_np_priv.h"
#include "aka_power.h"

#define FAKE_NP_COMMANDS 16

typedef struct {
    aka_session_info_t session;
    int volume;
    aka_session_cmd_t commands[FAKE_NP_COMMANDS];
    int32_t values[FAKE_NP_COMMANDS];
    int command_count;
    esp_err_t command_result;
    aka_power_status_t power;
    size_t queue_length;
    aka_tags_t tags;
    esp_err_t tags_result;
    aka_tags_cover_t cover;
    int tags_reads;
    int cover_reads;
    void (*during_tags)(void); // once, while the tags are read
    bool visible;
    int wakes;
    int locked; // the port's lock is held
    bool bluetooth;
    bool listening; // for the band levels
    uint8_t levels[AKA_BANDS_COUNT];
    int pictures; // views gathered
} fake_np_t;

extern fake_np_t fake_np;

// Stopped, volume 30, battery 76 %, Bluetooth on, full levels, no tags; also
// forgets the media.
void fake_np_reset(void);
// A local session that plays at `position_ms`.
void fake_np_playing(const char *title, const char *format, uint32_t position_ms,
                     uint32_t duration_ms);
