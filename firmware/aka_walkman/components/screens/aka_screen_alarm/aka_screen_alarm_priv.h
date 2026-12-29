// What the alarm and sleep screens need from the system, and what they share.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_clock.h"
#include "esp_err.h"

#define AKA_SCREEN_ALARM_SOURCES_MAX 40
#define AKA_SCREEN_ALARM_ZONE_MAX 64

typedef char aka_screen_source_t[AKA_CLOCK_SOURCE_MAX];

// PSRAM.
void *aka_screen_alarm_port_alloc(size_t bytes);
void aka_screen_alarm_port_free(void *memory); // NULL is allowed
// The sources an alarm can be given here: "last", the radio's stations, the
// playlists and the folder of the last track. Returns how many.
size_t aka_screen_alarm_port_sources(aka_screen_source_t *out, size_t max);
void aka_screen_alarm_port_zone(char *out, size_t size);
esp_err_t aka_screen_alarm_port_set_zone(const char *zone);
int aka_screen_alarm_port_auto_off_min(void); // 0: never
bool aka_screen_alarm_port_sleep_power_off(void);
esp_err_t aka_screen_alarm_port_set_sleep_power_off(bool on);

// aka_screen_sleep.c: something of the clock has changed. Any task.
void aka_screen_alarm_changed(void);
// Leaves the ring screen if the alarm is over.
void aka_screen_alarm_close_ring(void);
