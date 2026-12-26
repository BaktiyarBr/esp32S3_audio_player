#include "fake_dac.h"

#include <string.h>

#include "aka_cs43131_port.h"
#include "aka_cs43131_priv.h"
#include "unity.h"

#define MAX_REGISTERS 128
#define MAX_EVENTS 2048

#define CLASS_H_HV_EN 0x02
#define OUT_FS_MASK 0x30

static struct {
    uint32_t reg;
    uint8_t value;
} registers[MAX_REGISTERS];
static int register_count;
static fake_event_t events[MAX_EVENTS];
static int event_count;
static fake_setup_t setup;
static uint32_t pointer;
static uint8_t load_status;
static bool rail_on;
static bool reset_asserted;
static bool pdn_done;
static bool fail_armed;
static uint32_t fail_reg;
static uint8_t fail_value;

static void record(fake_kind_t kind, uint32_t reg, uint8_t value)
{
    TEST_ASSERT_LESS_THAN_INT(MAX_EVENTS, event_count);
    events[event_count++] = (fake_event_t){.kind = kind, .reg = reg, .value = value};
}

static void store(uint32_t reg, uint8_t value)
{
    for (int i = 0; i < register_count; i++) {
        if (registers[i].reg == reg) {
            registers[i].value = value;
            return;
        }
    }
    TEST_ASSERT_LESS_THAN_INT(MAX_REGISTERS, register_count);
    registers[register_count].reg = reg;
    registers[register_count++].value = value;
}

uint8_t fake_register(uint32_t reg)
{
    for (int i = 0; i < register_count; i++) {
        if (registers[i].reg == reg) {
            return registers[i].value;
        }
    }
    return 0;
}

// What a reset leaves behind, as far as the driver cares.
static void load_reset_values(void)
{
    register_count = 0;
    load_status = 0;
    pdn_done = false;
    store(CS_REG_PDN, CS_PDN_ALL);
    store(CS_REG_DEVID_AB, 0x43);
    store(CS_REG_DEVID_CD, 0x13);
    store(CS_REG_DEVID_E, 0x10);
    store(CS_REG_REVID, 0xB1);
    store(CS_REG_HP_OUTPUT, 0x30);
    store(CS_REG_CLASS_H, 0x1E);
}

fake_setup_t fake_default_setup(void)
{
    return (fake_setup_t){.hp_status = 0x40, .ohm_a = 33.0f, .ohm_b = 31.0f};
}

void fake_reset(fake_setup_t new_setup)
{
    setup = new_setup;
    event_count = 0;
    rail_on = false;
    reset_asserted = true;
    fail_armed = false;
    load_reset_values();
}

void fake_change_setup(fake_setup_t new_setup)
{
    setup = new_setup;
}

void fake_fail_write(uint32_t reg, uint8_t value)
{
    fail_armed = true;
    fail_reg = reg;
    fail_value = value;
}

bool fake_rail_on(void)
{
    return rail_on;
}

bool fake_reset_asserted(void)
{
    return reset_asserted;
}

int fake_event_count(void)
{
    return event_count;
}

fake_event_t fake_event(int index)
{
    TEST_ASSERT_TRUE(index >= 0 && index < event_count);
    return events[index];
}

int fake_find_register(uint32_t reg, int from)
{
    for (int i = from; i >= 0 && i < event_count; i++) {
        if (events[i].kind == FAKE_WRITE && events[i].reg == reg) {
            return i;
        }
    }
    return -1;
}

int fake_find_write(uint32_t reg, uint8_t value, int from)
{
    int index = fake_find_register(reg, from);
    while (index >= 0 && events[index].value != value) {
        index = fake_find_register(reg, index + 1);
    }
    return index;
}

bool fake_hv_never_set(void)
{
    for (int i = 0; i < event_count; i++) {
        if (events[i].kind != FAKE_WRITE) {
            continue;
        }
        if (events[i].reg == CS_REG_CLASS_H && (events[i].value & CLASS_H_HV_EN)) {
            return false;
        }
        if (events[i].reg == CS_REG_HP_OUTPUT && (events[i].value & OUT_FS_MASK) == OUT_FS_MASK) {
            return false;
        }
    }
    return true;
}

static bool answers(void)
{
    return !setup.no_ack && rail_on && !reset_asserted;
}

// The load block raises its status bits as the driver switches it.
static void follow_load_control(uint8_t value)
{
    if (value & 0x01) {
        load_status |= 0x04 | setup.load_error;
        uint16_t raw = (uint16_t)(((value & 0x10) ? setup.ohm_b : setup.ohm_a) * 8.0f);
        store(CS_REG_HPLOAD_DC_0, (uint8_t)raw);
        store(CS_REG_HPLOAD_DC_1, (uint8_t)(raw >> 8));
    } else if (value & 0x80) {
        load_status |= 0x01;
    } else if (fake_register(CS_REG_HPLOAD) & 0x80) {
        load_status |= 0x02;
    }
}

void aka_cs43131_port_lock(void) {}
void aka_cs43131_port_unlock(void) {}
void aka_cs43131_port_delay_ms(uint32_t ms) { (void)ms; }
void aka_cs43131_port_delay_us(uint32_t us) { (void)us; }

esp_err_t aka_cs43131_port_open(void)
{
    return ESP_OK;
}

esp_err_t aka_cs43131_port_set_rail(bool on)
{
    rail_on = on;
    record(FAKE_RAIL, 0, on);
    return ESP_OK;
}

esp_err_t aka_cs43131_port_set_reset(bool asserted)
{
    if (asserted && !reset_asserted) {
        load_reset_values();
    }
    reset_asserted = asserted;
    record(FAKE_RESET, 0, asserted);
    return ESP_OK;
}

esp_err_t aka_cs43131_port_write(const uint8_t *data, size_t size)
{
    if (!answers()) {
        return ESP_ERR_INVALID_STATE;
    }
    TEST_ASSERT_TRUE(size == 4 || size == 5);
    TEST_ASSERT_EQUAL_HEX8(0x00, data[3]); // control byte
    pointer = ((uint32_t)data[0] << 16) | ((uint32_t)data[1] << 8) | data[2];
    if (size == 5) {
        if (fail_armed && pointer == fail_reg && data[4] == fail_value) {
            fail_armed = false;
            return ESP_FAIL;
        }
        if (pointer == CS_REG_PDN && (data[4] & CS_PDN_HP) &&
            !(fake_register(CS_REG_PDN) & CS_PDN_HP)) {
            pdn_done = !setup.pdn_done_lost;
        }
        if (pointer == CS_REG_HPLOAD) {
            follow_load_control(data[4]);
        }
        record(FAKE_WRITE, pointer, data[4]);
        store(pointer, data[4]);
    }
    return ESP_OK;
}

esp_err_t aka_cs43131_port_read(uint8_t *data, size_t size)
{
    if (!answers()) {
        return ESP_ERR_INVALID_STATE;
    }
    TEST_ASSERT_EQUAL_INT(1, size);
    switch (pointer) {
    case CS_REG_INT_STATUS_1:
        *data = setup.pll_fails && fake_register(CS_REG_PLL_START) ? 0x12 : 0x14;
        *data |= pdn_done ? CS_INT1_PDN_DONE : 0;
        pdn_done = false; // reading clears
        break;
    case CS_REG_INT_STATUS_4:
        *data = load_status;
        load_status = 0; // reading clears
        break;
    case CS_REG_HP_STATUS:
        *data = setup.hp_status;
        break;
    default:
        *data = fake_register(pointer);
    }
    return ESP_OK;
}
