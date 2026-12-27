// ESP-IDF version of the port layer.
// The engine has no call that says whether a stream is open, and opening one
// over another one would take it over, so its state is read. The DAC driver has
// no call that says whether it is muted: its state is read too.
#include "../aka_audio/aka_audio_port.h"
#include "../aka_audio/aka_audio_priv.h"
#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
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

bool aka_dsd_port_dac_muted(void)
{
    aka_cs43131_port_lock();
    const bool muted = cs43131_state.muted;
    aka_cs43131_port_unlock();
    return muted;
}

void aka_dsd_port_delay_ms(uint32_t ms)
{
    // vTaskDelay(n) can return up to one tick early.
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}
