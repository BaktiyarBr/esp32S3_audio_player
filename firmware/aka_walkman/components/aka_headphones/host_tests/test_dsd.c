// A DSD file is not attenuated in software: the DAC's DSD volume takes the
// preamp of the profile.
#include <string.h>

#include "../aka_cs43131/aka_cs43131_priv.h"
#include "aka_hp_gate.h"
#include "aka_hp_sound.h"
#include "unity.h"

esp_err_t __wrap_cs43131_write_list(const cs43131_reg_t *list, size_t count);
esp_err_t __real_cs43131_write_list(const cs43131_reg_t *list, size_t count);

cs43131_state_t cs43131_state;

static struct {
    int pcm_a, pcm_b, dsd_a, dsd_b;
    int writes;
    int locked;
} fake;

// The gate (test_gate.c) is not in the way here.
uint8_t aka_hp_gate_value(uint32_t reg, uint8_t value)
{
    (void)reg;
    return value;
}

void aka_cs43131_port_lock(void)
{
    fake.locked++;
}
void aka_cs43131_port_unlock(void)
{
    fake.locked--;
}

esp_err_t __real_cs43131_write_list(const cs43131_reg_t *list, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        int *at = list[i].reg == CS_REG_PCM_VOL_A   ? &fake.pcm_a
                  : list[i].reg == CS_REG_PCM_VOL_B ? &fake.pcm_b
                  : list[i].reg == CS_REG_DSD_VOL_A ? &fake.dsd_a
                  : list[i].reg == CS_REG_DSD_VOL_B ? &fake.dsd_b
                                                    : NULL;
        TEST_ASSERT_NOT_NULL(at);
        *at = list[i].value;
        fake.writes++;
    }
    return ESP_OK;
}

// What the linker does on the board.
esp_err_t cs43131_write_list(const cs43131_reg_t *list, size_t count)
{
    return __wrap_cs43131_write_list(list, count);
}

// As the driver's volume write.
static void set_volume(uint8_t steps)
{
    const cs43131_reg_t volume[] = {{CS_REG_PCM_VOL_B, steps},
                                    {CS_REG_PCM_VOL_A, steps},
                                    {CS_REG_DSD_VOL_B, steps},
                                    {CS_REG_DSD_VOL_A, steps}};
    TEST_ASSERT_EQUAL(ESP_OK, cs43131_write_list(volume, 4));
    cs43131_state.volume_steps = steps;
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    cs43131_state = (cs43131_state_t){.on = true};
    aka_hp_preamp_set(0.0f);
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL(0, fake.locked);
}

static void test_no_preamp_changes_nothing(void)
{
    set_volume(60);
    TEST_ASSERT_EQUAL(60, fake.pcm_a);
    TEST_ASSERT_EQUAL(60, fake.dsd_a);
    TEST_ASSERT_EQUAL(60, fake.dsd_b);
}

static void test_a_volume_write_keeps_dsd_under_the_preamp(void)
{
    aka_hp_preamp_set(-6.2f);
    set_volume(60);
    TEST_ASSERT_EQUAL(60, fake.pcm_a); // PCM is attenuated in software
    TEST_ASSERT_EQUAL(60, fake.pcm_b);
    TEST_ASSERT_EQUAL(72, fake.dsd_a);
    TEST_ASSERT_EQUAL(72, fake.dsd_b);
    TEST_ASSERT_EQUAL(4, fake.writes); // each register once: never louder first
}

static void test_a_new_preamp_is_followed(void)
{
    set_volume(60);
    aka_hp_preamp_set(-12.0f);
    aka_hp_dsd_follow_preamp();
    TEST_ASSERT_EQUAL(84, fake.dsd_a);
    TEST_ASSERT_EQUAL(84, fake.dsd_b);
    TEST_ASSERT_EQUAL(60, fake.pcm_a);
    aka_hp_preamp_set(0.0f);
    aka_hp_dsd_follow_preamp();
    TEST_ASSERT_EQUAL(60, fake.dsd_a);
    TEST_ASSERT_EQUAL(60, fake.dsd_b);
}

static void test_it_never_wraps_to_louder(void)
{
    aka_hp_preamp_set(-24.0f);
    set_volume(250);
    TEST_ASSERT_EQUAL(255, fake.dsd_a);
}

static void test_a_dac_that_is_off_is_left_alone(void)
{
    cs43131_state.on = false;
    aka_hp_preamp_set(-6.0f);
    aka_hp_dsd_follow_preamp();
    TEST_ASSERT_EQUAL(0, fake.writes);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_preamp_changes_nothing);
    RUN_TEST(test_a_volume_write_keeps_dsd_under_the_preamp);
    RUN_TEST(test_a_new_preamp_is_followed);
    RUN_TEST(test_it_never_wraps_to_louder);
    RUN_TEST(test_a_dac_that_is_off_is_left_alone);
    return UNITY_END();
}
