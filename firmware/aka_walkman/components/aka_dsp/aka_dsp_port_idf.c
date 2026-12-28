// aka_dsp on the board: its locks, the clock, how it learns of a new stream and
// of a DAC that has come up, and the module.
#include "aka_audio.h"
#include "aka_cs43131.h"
#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "aka_module.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define MODULE_PRIORITY 220 // services: after the player, whose transform it sets

// The tag lookup: on the player's core, below the player, which waits for it.
#define LOOKUP_CORE 1
#define LOOKUP_PRIORITY 5
#define LOOKUP_STACK_BYTES (16 * 1024) // as for the library, which reads tags too

static SemaphoreHandle_t settings_lock;
static StaticSemaphore_t settings_lock_memory;
static portMUX_TYPE shared_lock = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t lookup_wanted;
static SemaphoreHandle_t lookup_answered;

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

static void lookup_task(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(lookup_wanted, portMAX_DELAY);
        aka_dsp_lookup_serve();
    }
}

esp_err_t aka_dsp_port_lookup_start(void)
{
    lookup_wanted = xSemaphoreCreateBinary();
    lookup_answered = xSemaphoreCreateBinary();
    if (lookup_wanted == NULL || lookup_answered == NULL) {
        return ESP_ERR_NO_MEM;
    }
    // Stack in PSRAM: the task only reads the card.
    return xTaskCreatePinnedToCoreWithCaps(lookup_task, "dsp_tags", LOOKUP_STACK_BYTES, NULL,
                                           LOOKUP_PRIORITY, NULL, LOOKUP_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                   == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

void aka_dsp_port_lookup_post(void)
{
    xSemaphoreGive(lookup_wanted);
}

void aka_dsp_port_lookup_done(void)
{
    xSemaphoreGive(lookup_answered);
}

bool aka_dsp_port_lookup_wait(uint32_t ms)
{
    return xSemaphoreTake(lookup_answered, pdMS_TO_TICKS(ms)) == pdTRUE;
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
