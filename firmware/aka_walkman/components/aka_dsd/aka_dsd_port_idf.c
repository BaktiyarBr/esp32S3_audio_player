// ESP-IDF version of the port layer.
// The engine has no call that says whether a stream is open, and opening one
// over another one would take it over, so its state is read.
#include "../aka_audio/aka_audio_port.h"
#include "../aka_audio/aka_audio_priv.h"
#include "aka_dsd_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

bool aka_dsd_port_audio_busy(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    const bool open = audio_state.open;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    return open;
}

void aka_dsd_port_delay_ms(uint32_t ms)
{
    // vTaskDelay(n) can return up to one tick early.
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}
