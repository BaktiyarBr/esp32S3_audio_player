// Register access over the control port: a 3 byte address, a control byte (no
// auto-increment), then one data byte.
#include "aka_cs43131_port.h"
#include "aka_cs43131_priv.h"

#define ADDRESS_BYTES 4 // register address and control byte

#define ADDRESS_OF(reg) \
    (uint8_t)((reg) >> 16), (uint8_t)((reg) >> 8), (uint8_t)(reg), 0x00

esp_err_t cs43131_write(uint32_t reg, uint8_t value)
{
    const uint8_t frame[ADDRESS_BYTES + 1] = {ADDRESS_OF(reg), value};
    return aka_cs43131_port_write(frame, sizeof(frame));
}

esp_err_t cs43131_read(uint32_t reg, uint8_t *value)
{
    const uint8_t frame[ADDRESS_BYTES] = {ADDRESS_OF(reg)};
    esp_err_t err = aka_cs43131_port_write(frame, sizeof(frame));
    if (err != ESP_OK) {
        return err;
    }
    return aka_cs43131_port_read(value, 1);
}

esp_err_t cs43131_write_list(const cs43131_reg_t *list, size_t count)
{
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < count && err == ESP_OK; i++) {
        err = cs43131_write(list[i].reg, list[i].value);
    }
    return err;
}

esp_err_t cs43131_pdn(uint8_t set, uint8_t clear)
{
    uint8_t next = (uint8_t)((cs43131_state.pdn | set) & ~clear);
    esp_err_t err = cs43131_write(CS_REG_PDN, next);
    if (err == ESP_OK) {
        cs43131_state.pdn = next;
    }
    return err;
}

esp_err_t cs43131_wait_status(uint8_t good, uint8_t bad)
{
    for (int waited = 0; waited < CS_WAIT_TIMEOUT_MS; waited++) {
        uint8_t status = 0;
        esp_err_t err = cs43131_read(CS_REG_INT_STATUS_1, &status);
        if (err != ESP_OK) {
            return err;
        }
        if (status & good) {
            return ESP_OK;
        }
        if (status & bad) {
            return ESP_FAIL;
        }
        aka_cs43131_port_delay_ms(1);
    }
    return ESP_ERR_TIMEOUT;
}
