// The playback task: it pulls what is due from upstream's receiver and writes it
// into aka_audio. It also answers upstream's audio_output.h questions about
// timing. Every call here comes from the control task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// Why the output is silent although a sender is playing.
#define AKA_AP_HOLD_NETWORK 0x1u // Wi-Fi is gone
#define AKA_AP_HOLD_LOCAL 0x2u   // the local player has the audio engine
#define AKA_AP_HOLD_USER 0x4u    // paused on the player, the sender cannot be told

// ESP_ERR_NO_MEM.
esp_err_t aka_ap_output_start(void);
// Silences, closes the engine and ends the task.
void aka_ap_output_stop(void);

// Whether a sender's stream is up. A new one starts its counts anew.
void aka_ap_output_session(bool active);
void aka_ap_output_hold(unsigned reason, bool on);
unsigned aka_ap_output_holds(void);

// Sets AKA_AP_HOLD_LOCAL and returns once the engine is closed. True if the
// hold is new: the receiver had the output until now. From any task.
bool aka_ap_output_yield(void);
// Setting airplay_48k.
void aka_ap_output_set_48k(bool on);

// Of the stream so far (or of the last one): times the output ran dry or had a
// hole to fill, and what is buffered now, in ms.
void aka_ap_output_stats(uint32_t *underruns, uint32_t *buffer_ms);

// The loudest sample written since the last call, 0 to 32768: whether what a
// sender plays really reaches the audio engine, which "no underruns" does not say.
uint32_t aka_ap_output_take_peak(void);
