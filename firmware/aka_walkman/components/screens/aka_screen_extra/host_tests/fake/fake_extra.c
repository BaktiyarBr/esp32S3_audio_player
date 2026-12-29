#include <stdio.h>

#include "fake_extra.h"
#include "unity.h"

fake_extra_t fake_extra;

void fake_extra_reset(void)
{
    fake_extra = (fake_extra_t){
        .idle = true,
        .sd_mounted = true,
        .battery_percent = 42,
        .sources = 1u << AKA_EXTRA_SOURCE_LOCAL,
        .minutes_to_full = -1,
        .mode = "local",
    };
}

uint32_t aka_extra_port_now_ms(void)
{
    return fake_ui.now_ms;
}

void aka_extra_port_lock(void)
{
    TEST_ASSERT_EQUAL_MESSAGE(0, fake_extra.locks, "locked twice");
    fake_extra.locks++;
}

void aka_extra_port_unlock(void)
{
    TEST_ASSERT_EQUAL_MESSAGE(1, fake_extra.locks, "not locked");
    fake_extra.locks--;
}

void aka_extra_port_wake(void) {}

const char *aka_extra_port_version(void)
{
    return "1.4.0";
}

bool aka_extra_port_idle(void)
{
    return fake_extra.idle;
}

bool aka_extra_port_sd_mounted(void)
{
    return fake_extra.sd_mounted;
}

int aka_extra_port_battery_percent(void)
{
    return fake_extra.battery_percent;
}

int aka_extra_port_minutes_to_full(void)
{
    return fake_extra.minutes_to_full;
}

const char *aka_extra_port_mode(void)
{
    return fake_extra.mode;
}

unsigned aka_extra_port_sources(void)
{
    return fake_extra.sources;
}

void aka_extra_port_post_source(const char *mode)
{
    snprintf(fake_extra.posted, sizeof(fake_extra.posted), "%s", mode);
    fake_extra.posts++;
}

void aka_extra_port_meter(bool on)
{
    fake_extra.listening += on ? 1 : -1;
}

aka_extra_levels_t aka_extra_port_levels(void)
{
    return fake_extra.levels;
}
