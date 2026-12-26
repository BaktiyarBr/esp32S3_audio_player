// The `vol`, `rg`, `eq` and `dsp` console commands.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_console.h"
#include "aka_dsp.h"

#define VOL_USAGE "usage: vol [0-100]"
#define RG_USAGE "usage: rg [off|track|album] | rg preamp <-12..12>"
#define EQ_USAGE \
    "usage: eq [on|off] | eq preset <name> | eq band <0-9> <hz> <gain_db> <q>"

static const char *const RG_NAMES[AKA_DSP_RG_COUNT] = {
    [AKA_DSP_RG_OFF] = "off", [AKA_DSP_RG_TRACK] = "track", [AKA_DSP_RG_ALBUM] = "album"};

static bool parse_whole(const char *text, int *value)
{
    char *end = NULL;
    errno = 0;
    const long parsed = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || parsed < 0 || parsed > 100000) {
        return false;
    }
    *value = (int)parsed;
    return true;
}

// The range is checked by the setter, which also refuses "nan" and "inf".
static bool parse_real(const char *text, float *value)
{
    char *end = NULL;
    *value = strtof(text, &end);
    return end != text && *end == '\0';
}

static void print_volume(void)
{
    const int volume = aka_dsp_volume();
    printf("dsp: vol=%d db=%.1f\n", volume, (double)aka_dsp_volume_db(volume));
}

static esp_err_t cmd_vol(int argc, char **argv)
{
    if (argc == 2) {
        int volume = 0;
        const esp_err_t err = parse_whole(argv[1], &volume) ? aka_dsp_set_volume(volume)
                                                            : ESP_ERR_INVALID_ARG;
        if (err == ESP_ERR_INVALID_ARG) {
            return aka_console_fail(VOL_USAGE);
        }
        if (err != ESP_OK) {
            return aka_console_fail(err == ESP_ERR_INVALID_STATE ? "DAC is off"
                                                                 : esp_err_to_name(err));
        }
    } else if (argc != 1) {
        return aka_console_fail(VOL_USAGE);
    }
    print_volume();
    return ESP_OK;
}

static void print_rg(void)
{
    printf("dsp: rg=%s preamp=%.1f\n", RG_NAMES[aka_dsp_rg_mode()],
           (double)aka_dsp_rg_preamp());
}

static esp_err_t set_rg(int argc, char **argv)
{
    float db = 0.0f;
    if (argc == 3 && strcmp(argv[1], "preamp") == 0 && parse_real(argv[2], &db)) {
        return aka_dsp_set_rg_preamp(db);
    }
    for (int mode = 0; argc == 2 && mode < AKA_DSP_RG_COUNT; mode++) {
        if (strcmp(argv[1], RG_NAMES[mode]) == 0) {
            return aka_dsp_set_rg_mode((aka_dsp_rg_mode_t)mode);
        }
    }
    return ESP_ERR_INVALID_ARG;
}

static esp_err_t cmd_rg(int argc, char **argv)
{
    if (argc > 1 && set_rg(argc, argv) != ESP_OK) {
        return aka_console_fail(RG_USAGE);
    }
    print_rg();
    return ESP_OK;
}

static void print_eq(void)
{
    printf("dsp: eq=%s preset=%s\n", aka_dsp_eq_enabled() ? "on" : "off",
           aka_dsp_preset_name(aka_dsp_eq_preset()));
}

static void print_bands(void)
{
    aka_dsp_band_t band;
    for (size_t i = 0; aka_dsp_eq_band(i, &band) == ESP_OK; i++) {
        printf("dsp: band %u hz=%.0f gain_db=%.1f q=%.2f\n", (unsigned)i, (double)band.hz,
               (double)band.gain_db, (double)band.q);
    }
}

static esp_err_t set_preset(const char *name)
{
    for (int preset = 0; preset < AKA_DSP_PRESET_COUNT; preset++) {
        if (strcasecmp(name, aka_dsp_preset_name((aka_dsp_preset_t)preset)) == 0) {
            return aka_dsp_set_eq_preset((aka_dsp_preset_t)preset);
        }
    }
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t set_band(char **argv)
{
    int index = 0;
    aka_dsp_band_t band;
    if (!parse_whole(argv[2], &index) || !parse_real(argv[3], &band.hz)
        || !parse_real(argv[4], &band.gain_db) || !parse_real(argv[5], &band.q)) {
        return ESP_ERR_INVALID_ARG;
    }
    return aka_dsp_set_eq_band((size_t)index, &band);
}

static esp_err_t cmd_eq(int argc, char **argv)
{
    if (argc == 1) {
        print_eq();
        print_bands();
        return ESP_OK;
    }
    if (argc == 2 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0)) {
        aka_dsp_set_eq_enabled(strcmp(argv[1], "on") == 0);
    } else if (argc == 3 && strcmp(argv[1], "preset") == 0) {
        if (set_preset(argv[2]) != ESP_OK) {
            return aka_console_fail("presets: Flat, Warm, Bass+, Vocal, Custom");
        }
    } else if (argc != 6 || strcmp(argv[1], "band") != 0 || set_band(argv) != ESP_OK) {
        return aka_console_fail(EQ_USAGE);
    }
    print_eq();
    return ESP_OK;
}

static esp_err_t cmd_dsp(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "stats") != 0) {
        return aka_console_fail("usage: dsp stats");
    }
    printf("dsp: cpu_pct=%u\n", aka_dsp_cpu_pct());
    return ESP_OK;
}

AKA_CONSOLE_CMD(vol, "vol [0-100]: volume", cmd_vol);
AKA_CONSOLE_CMD(rg, "rg off|track|album | rg preamp <db>: ReplayGain", cmd_rg);
AKA_CONSOLE_CMD(eq, "eq on|off | eq preset <name> | eq band <i> <hz> <db> <q>: equaliser",
                cmd_eq);
AKA_CONSOLE_CMD(dsp, "dsp stats: CPU use of the equaliser", cmd_dsp);
