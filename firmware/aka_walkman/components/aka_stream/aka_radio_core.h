// What the radio does: one station at a time, from the request to the sound,
// through drops and pauses. One task calls it. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_radio.h"
#include "aka_session.h"

#define AKA_RADIO_TAG "radio"
#define AKA_RADIO_SOURCE "radio" // the session's name

typedef enum {
    AKA_RADIO_PLAY, // station `index`
    AKA_RADIO_STOP,
    AKA_RADIO_TOGGLE,
    AKA_RADIO_NEXT,
    AKA_RADIO_PREV,
    AKA_RADIO_QUIT, // the task's: the mode is being left
    // What the player reports while it plays the radio.
    AKA_RADIO_PLAYER_PAUSED, // by a phone call, the console, ...
    AKA_RADIO_PLAYER_RESUMED,
    AKA_RADIO_PLAYER_FAILED,
} aka_radio_op_t;

typedef struct {
    aka_radio_op_t op;
    size_t index;
    uint32_t asked_ms; // of a PLAY: one that waited too long is dropped
} aka_radio_cmd_t;

typedef enum {
    AKA_RADIO_IDLE,
    AKA_RADIO_NETWORK,   // waiting for Wi-Fi
    AKA_RADIO_OPENING,   // connecting and filling the buffer
    AKA_RADIO_PLAYING,
    AKA_RADIO_BUFFERING, // the buffer ran empty
    AKA_RADIO_PAUSED,    // disconnected; goes on live
} aka_radio_phase_t;

#define AKA_RADIO_NETWORK_TIMEOUT_MS 20000
#define AKA_RADIO_OPEN_TIMEOUT_MS 15000

void aka_radio_core_command(const aka_radio_cmd_t *command);
// Looks at the stream and the player: a few times a second while it is not idle.
void aka_radio_core_step(void);
// Stops and forgets everything, the station that was played apart.
void aka_radio_core_end(void);

aka_radio_phase_t aka_radio_core_phase(void);
// The station that is playing, opening or paused, or -1.
int aka_radio_core_station(void);

// ---------------- what it needs: aka_radio_rtos.c, or a fake ----------------

uint32_t aka_radio_port_now_ms(void);
void *aka_radio_port_alloc(size_t bytes); // PSRAM
void aka_radio_port_free(void *memory);
const char *aka_radio_port_list_path(void);
void aka_radio_port_wifi(bool wanted); // takes or gives back its hold, once
bool aka_radio_port_wifi_up(void);
// aka_player_play_src(), aka_player_stop(), and whether the player holds
// anything.
esp_err_t aka_radio_port_play(aka_src_t *src, const char *hint, const aka_session_info_t *info);
void aka_radio_port_stop_player(void);
void aka_radio_port_resume_player(void);
bool aka_radio_port_player_busy(void);
// Publishes to the radio's session, which becomes the active one.
void aka_radio_port_session(const aka_session_info_t *info);
void aka_radio_port_session_end(void);
void aka_radio_port_toast(const char *text);
