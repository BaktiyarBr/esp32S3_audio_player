// pthread version of the shutdown runner's port layer.
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>

#include "aka_shutdown_port.h"

#define MS_PER_S 1000
#define NS_PER_MS 1000000L

typedef struct {
    aka_shutdown_fn fn;
    esp_err_t rc;
} job_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

void aka_shutdown_port_lock(void)
{
    pthread_mutex_lock(&lock);
}

void aka_shutdown_port_unlock(void)
{
    pthread_mutex_unlock(&lock);
}

uint32_t aka_shutdown_port_now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)(now.tv_sec * MS_PER_S + now.tv_nsec / NS_PER_MS);
}

static void *run_job(void *arg)
{
    job_t *job = arg;
    job->rc = job->fn();
    return NULL;
}

bool aka_shutdown_port_call(aka_shutdown_t *handler, uint32_t budget_ms, esp_err_t *rc)
{
    // An overrunning job is left running, so it is only freed when joined.
    job_t *job = malloc(sizeof(*job));
    if (job == NULL) {
        *rc = ESP_ERR_NO_MEM;
        return true;
    }
    *job = (job_t){.fn = handler->fn};
    pthread_t thread;
    if (pthread_create(&thread, NULL, run_job, job) != 0) {
        free(job);
        *rc = ESP_FAIL;
        return true;
    }

    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    long ns = until.tv_nsec + (long)(budget_ms % MS_PER_S) * NS_PER_MS;
    until.tv_sec += budget_ms / MS_PER_S + ns / (MS_PER_S * NS_PER_MS);
    until.tv_nsec = ns % (MS_PER_S * NS_PER_MS);

    if (pthread_timedjoin_np(thread, NULL, &until) != 0) {
        pthread_detach(thread);
        return false;
    }
    *rc = job->rc;
    free(job);
    return true;
}
