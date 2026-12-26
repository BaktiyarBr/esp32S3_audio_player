// aka_dsp on the board: its locks, the clock, how it learns of a new stream and
// of a DAC that has come up, and the module.
#include "aka_audio.h"
#include "aka_cs43131.h"
#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "aka_module.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define MODULE_PRIORITY 220 // services: after the player, whose transform it sets

static SemaphoreHandle_t settings_lock;
static StaticSemaphore_t settings_lock_memory;
static portMUX_TYPE shared_lock = portMUX_INITIALIZER_UNLOCKED;

__attribute__((constructor)) static void create_lock(void)
{
    settings_lock = xSemaphoreCreateMutexStatic(&settings_lock_memory);
}

void aka_dsp_port_lock(void)
{
    xSemaphoreTake(settings_lock, portMAX_DELAY);
}

void aka_dsp_port_unlock(void)
{
    xSemaphoreGive(settings_lock);
}

void aka_dsp_port_shared_lock(void)
{
    taskENTER_CRITICAL(&shared_lock);
}

void aka_dsp_port_shared_unlock(void)
{
    taskEXIT_CRITICAL(&shared_lock);
}

int64_t aka_dsp_port_now_us(void)
{
    return esp_timer_get_time();
}

// The engine does not say what format its stream has, and the filters need the
// rate before the first block. So the linker sends every aka_audio_open through
// here (see CMakeLists.txt).
esp_err_t __real_aka_audio_open(int rate, int bits, int channels, uint32_t flags);
esp_err_t __wrap_aka_audio_open(int rate, int bits, int channels, uint32_t flags);

esp_err_t __wrap_aka_audio_open(int rate, int bits, int channels, uint32_t flags)
{
    const esp_err_t err = __real_aka_audio_open(rate, bits, channels, flags);
    if (err == ESP_OK) {
        aka_dsp_stream_opened(rate, bits, flags);
    }
    return err;
}

// Likewise every aka_cs43131_init (`dac on`, an engine restart), after which the
// DAC may be far louder than the volume that was set.
esp_err_t __real_aka_cs43131_init(void);
esp_err_t __wrap_aka_cs43131_init(void);

esp_err_t __wrap_aka_cs43131_init(void)
{
    const esp_err_t err = __real_aka_cs43131_init();
    if (err == ESP_OK) {
        aka_dsp_dac_ready();
    }
    return err;
}

static esp_err_t dsp_init(void)
{
    aka_dsp_start(); // a part that fails is logged; the rest still works
    return ESP_OK;
}

AKA_MODULE(aka_dsp, dsp_init, MODULE_PRIORITY);
