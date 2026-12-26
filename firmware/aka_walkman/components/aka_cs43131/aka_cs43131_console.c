// The `dac` console command.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_cs43131_priv.h"

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

#define DAC_HELP                                                              \
    "DAC: dac id | dac vol <db> | dac mute <0|1> | dac gain <low|mid|high> | " \
    "dac regs | dac fmt <rate> <bits> | dac off | dac on | dac hp | dac load"

// Printed by `dac regs`.
static const uint32_t KEY_REGISTERS[] = {
    CS_REG_CLOCKING,  CS_REG_SPRATE,    CS_REG_SPSIZE,    CS_REG_PAD_CFG,
    CS_REG_PDN,       CS_REG_PLL_START, CS_REG_ASP_CLOCK, CS_REG_DSD_CTL1,
    CS_REG_DSD_CTL2,  CS_REG_HP_OUTPUT, CS_REG_PCM_VOL_B, CS_REG_PCM_VOL_A,
    CS_REG_PCM_CTL1,  CS_REG_CLASS_H,   CS_REG_HP_DETECT, CS_REG_HP_STATUS,
};

static esp_err_t fail(esp_err_t err)
{
    switch (err) {
    case ESP_OK:
        return ESP_OK;
    case ESP_ERR_INVALID_STATE:
        return aka_console_fail("DAC is off");
    default:
        return aka_console_fail("%s", esp_err_to_name(err));
    }
}

static bool parse_int(const char *text, int *value)
{
    char *end = NULL;
    errno = 0;
    long parsed = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || parsed < 0 || parsed > 1000000) {
        return false;
    }
    *value = (int)parsed;
    return true;
}

static esp_err_t dac_id(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    uint32_t id = 0;
    uint8_t revision = 0;
    esp_err_t err = cs43131_read_id(&id, &revision);
    if (err == ESP_OK) {
        printf("cs43131: id=0x%05" PRIX32 " rev=%02X\n", id, revision);
    }
    return fail(err);
}

static esp_err_t dac_vol(int argc, char **argv)
{
    (void)argc;
    char *end = NULL;
    float db = strtof(argv[2], &end);
    if (end == argv[2] || *end != '\0') {
        return aka_console_fail("usage: dac vol <db>");
    }
    esp_err_t err = aka_cs43131_set_volume_db(db);
    if (err == ESP_ERR_INVALID_ARG) {
        return aka_console_fail("usage: dac vol <db>");
    }
    return fail(err);
}

static esp_err_t dac_mute(int argc, char **argv)
{
    (void)argc;
    if (strcmp(argv[2], "0") != 0 && strcmp(argv[2], "1") != 0) {
        return aka_console_fail("usage: dac mute <0|1>");
    }
    return fail(aka_cs43131_mute(argv[2][0] == '1'));
}

static esp_err_t dac_gain(int argc, char **argv)
{
    (void)argc;
    static const char *const NAMES[] = {
        [AKA_CS43131_GAIN_LOW] = "low",
        [AKA_CS43131_GAIN_MID] = "mid",
        [AKA_CS43131_GAIN_HIGH] = "high",
    };
    for (size_t i = 0; i < COUNT_OF(NAMES); i++) {
        if (strcmp(argv[2], NAMES[i]) == 0) {
            return fail(aka_cs43131_set_gain((aka_cs43131_gain_t)i));
        }
    }
    return aka_console_fail("usage: dac gain <low|mid|high>");
}

static esp_err_t dac_regs(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (size_t i = 0; i < COUNT_OF(KEY_REGISTERS); i++) {
        uint8_t value = 0;
        esp_err_t err = cs43131_dump_register(KEY_REGISTERS[i], &value);
        if (err != ESP_OK) {
            return fail(err);
        }
        printf("reg 0x%05" PRIX32 "=0x%02X\n", KEY_REGISTERS[i], value);
    }
    return ESP_OK;
}

static esp_err_t dac_fmt(int argc, char **argv)
{
    (void)argc;
    int rate = 0;
    int bits = 0;
    if (!parse_int(argv[2], &rate) || !parse_int(argv[3], &bits)) {
        return aka_console_fail("usage: dac fmt <rate> <bits>");
    }
    esp_err_t err = aka_cs43131_set_format(rate, bits);
    if (err == ESP_ERR_INVALID_ARG) {
        return aka_console_fail("unsupported format rate=%d bits=%d", rate, bits);
    }
    return fail(err);
}

static esp_err_t dac_off(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = aka_cs43131_power_down();
    return err == ESP_OK ? ESP_OK : aka_console_fail("%s", esp_err_to_name(err));
}

static esp_err_t dac_on(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = aka_cs43131_init();
    return err == ESP_OK ? ESP_OK : aka_console_fail("%s", esp_err_to_name(err));
}

static esp_err_t dac_hp(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    bool present = false;
    uint8_t status = 0;
    esp_err_t err = cs43131_hp_status(&present, &status);
    if (err == ESP_OK) {
        printf("cs43131: hp present=%d reg=0x%02X\n", present ? 1 : 0, status);
    }
    return fail(err);
}

static esp_err_t dac_load(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    float ohm[2] = {0};
    esp_err_t err = cs43131_measure_channels(ohm);
    switch (err) {
    case ESP_OK:
        printf("cs43131: load ohm_a=%.1f ohm_b=%.1f\n", (double)ohm[0], (double)ohm[1]);
        return ESP_OK;
    case ESP_ERR_INVALID_STATE:
        return aka_console_fail("DAC is off or playing (dac mute 1 first)");
    case ESP_ERR_NOT_FOUND:
        return aka_console_fail("nothing plugged in");
    case ESP_ERR_INVALID_RESPONSE:
        return aka_console_fail("load out of range");
    default:
        return fail(err);
    }
}

typedef struct {
    const char *name;
    int argc; // including "dac" and the name
    aka_console_fn run;
} subcommand_t;

static const subcommand_t SUBCOMMANDS[] = {
    {"id", 2, dac_id},     {"vol", 3, dac_vol},   {"mute", 3, dac_mute},
    {"gain", 3, dac_gain}, {"regs", 2, dac_regs}, {"fmt", 4, dac_fmt},
    {"off", 2, dac_off},   {"on", 2, dac_on},     {"hp", 2, dac_hp},
    {"load", 2, dac_load},
};

static esp_err_t cmd_dac(int argc, char **argv)
{
    for (size_t i = 0; argc >= 2 && i < COUNT_OF(SUBCOMMANDS); i++) {
        if (argc == SUBCOMMANDS[i].argc && strcmp(argv[1], SUBCOMMANDS[i].name) == 0) {
            return SUBCOMMANDS[i].run(argc, argv);
        }
    }
    return aka_console_fail("usage: dac id|vol|mute|gain|regs|fmt|off|on|hp|load (see help)");
}

AKA_CONSOLE_CMD(dac, DAC_HELP, cmd_dac);
