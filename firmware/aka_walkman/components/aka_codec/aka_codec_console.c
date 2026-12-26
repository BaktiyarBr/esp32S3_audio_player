// The `decode` console command.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_codec_priv.h"
#include "aka_console.h"
#include "aka_decode_run.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// Decoding runs on the audio core, as playback will, below everything audible,
// with a stack that the hungrier codecs fit in.
#define DECODE_CORE 1
#define DECODE_PRIORITY 2
#define DECODE_STACK_BYTES (32 * 1024)
#define BUFFER_BYTES \
    (AKA_DECODE_BUFFER_FRAMES * AKA_CODEC_CHANNELS_MAX * sizeof(int32_t))

typedef struct {
    const char *path;
    uint64_t seek_frame;
    int32_t *buffer;
    SemaphoreHandle_t done;
    esp_err_t err;
    aka_decode_result_t result;
} job_t;

// Lets the idle task of the core run, which feeds the task watchdog.
static void pause_one_tick(void)
{
    vTaskDelay(1);
}

static void decode_task(void *arg)
{
    job_t *job = arg;
    job->err = aka_decode_run(job->path, job->seek_frame, job->buffer, pause_one_tick,
                              &job->result);
    xSemaphoreGive(job->done);
    vTaskSuspend(NULL); // run_job() deletes the task and frees its stack
}

static bool start_task(job_t *job, UBaseType_t stack_caps, TaskHandle_t *task)
{
    return xTaskCreatePinnedToCoreWithCaps(decode_task, "decode", DECODE_STACK_BYTES, job,
                                           DECODE_PRIORITY, task, DECODE_CORE,
                                           stack_caps) == pdPASS;
}

// Runs the job in its own task and waits for it.
static esp_err_t run_job(job_t *job)
{
    job->done = xSemaphoreCreateBinary();
    if (job->done == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = ESP_ERR_NO_MEM;
    TaskHandle_t task = NULL;
    // An internal stack decodes faster; PSRAM will do. While something plays,
    // there is often no internal block left that is big enough. The decoder
    // never writes flash, which a task with its stack in PSRAM must not do.
    if (start_task(job, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, &task)
        || start_task(job, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, &task)) {
        xSemaphoreTake(job->done, portMAX_DELAY);
        vTaskDeleteWithCaps(task);
        err = job->err;
    }
    vSemaphoreDelete(job->done);
    return err;
}

// Internal memory is what makes the decode fast; PSRAM will do.
static int32_t *alloc_buffer(void)
{
    int32_t *buffer = heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return buffer != NULL ? buffer : heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_DEFAULT);
}

static bool parse_frame(const char *text, uint64_t *frame)
{
    char *end = NULL;
    errno = 0;
    *frame = strtoull(text, &end, 10);
    return text[0] >= '0' && text[0] <= '9' && *end == '\0' && errno == 0
           && *frame != AKA_DECODE_NO_SEEK;
}

static void print_result(const char *path, const aka_decode_result_t *result)
{
    const char *slash = strrchr(path, '/');
    printf("codec: file=%s rate=%" PRIu32 " bits=%u ch=%u frames=%" PRIu64 " decode_ms=%" PRIu32
           " crc32=%08" PRIx32 " rms_l=%.2f rms_r=%.2f\n",
           slash == NULL ? path : slash + 1, result->info.sample_rate,
           (unsigned)result->info.bit_depth, (unsigned)result->info.channels, result->frames,
           result->decode_ms, result->crc32, (double)result->rms_l, (double)result->rms_r);
}

static esp_err_t cmd_decode(int argc, char **argv)
{
    job_t job = {.seek_frame = AKA_DECODE_NO_SEEK};
    const bool seek = argc == 4 && strcmp(argv[2], "seek") == 0;
    if (argc != 2 && !(seek && parse_frame(argv[3], &job.seek_frame))) {
        return aka_console_fail("usage: decode <path> [seek <frame>]");
    }
    job.path = argv[1];
    job.buffer = alloc_buffer();
    if (job.buffer == NULL) {
        return aka_console_fail("no memory");
    }
    esp_err_t err = run_job(&job);
    heap_caps_free(job.buffer);
    if (err != ESP_OK) {
        return aka_console_fail("%s", aka_codec_err_name(err));
    }
    print_result(job.path, &job.result);
    return ESP_OK;
}

AKA_CONSOLE_CMD(decode, "decode <path> [seek <frame>]: decode a file without playing it",
                cmd_decode);
