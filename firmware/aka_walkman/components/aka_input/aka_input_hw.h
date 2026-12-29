// The encoder pins, the key ladders on the ADC, the tactile button and event
// posting.
#pragma once

#include "aka_input_priv.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

// Sets up the tactile button and the two ladder channels. Logs what failed.
esp_err_t aka_input_hw_keys_init(void);
// Makes PIN_ENC_A and PIN_ENC_B inputs.
esp_err_t aka_input_hw_encoder_init(void);
// The encoder levels, A << 1 | B.
uint8_t aka_input_hw_encoder_levels(void);
// Sends an AKA_INPUT_MSG_ENCODER to the queue on every edge of either channel.
esp_err_t aka_input_hw_encoder_watch(QueueHandle_t queue);
uint32_t aka_input_hw_now_ms(void);
