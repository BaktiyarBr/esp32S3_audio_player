// The `hp` and `profile` commands and the choice of a profile for a load.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_hp_commands.h"
#include "aka_hp_measure.h"
#include "aka_hp_port.h"
#include "aka_hp_sound.h"
#include "aka_sd.h"
#include "aka_settings.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "hp";

// Names picked by hand, one a line, the newest first.
AKA_SETTING(hp_pref, STRING, "", 0, AKA_SETTING_STRING_MAX, 0);

static aka_hp_list_t *list; // of the last read, in PSRAM
static char preferred[AKA_SETTING_TEXT_MAX];

static enum { NOTHING, USE, OFF } pending;
static aka_hp_profile_t found; // for `pending` USE

esp_err_t aka_hp_commands_init(void)
{
    list = heap_caps_calloc_prefer(1, sizeof(*list), 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                   MALLOC_CAP_DEFAULT);
    return list != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

// The file as it is now: it may have been changed on the card or over the web.
static esp_err_t read_profiles(void)
{
    list->count = 0;
    if (!aka_sd_is_mounted()) {
        return ESP_ERR_NOT_FOUND;
    }
    const esp_err_t err = aka_hp_store_load(AKA_HP_PROFILES_FILE, list);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        ESP_LOGE(TAG, "%s rc=%s", AKA_HP_PROFILES_FILE, esp_err_to_name(err));
    }
    return err;
}

static const char *read_preferred(void)
{
    if (aka_settings_get_str("hp_pref", preferred, sizeof(preferred)) != ESP_OK) {
        preferred[0] = '\0';
    }
    return preferred;
}

bool aka_hp_port_profile_find(float ohm, aka_cs43131_gain_t *gain)
{
    pending = NOTHING;
    const esp_err_t err = read_profiles();
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return false;
    }
    const aka_hp_profile_t *chosen = aka_hp_list_select(list, ohm, read_preferred());
    if (chosen != NULL) {
        found = *chosen;
        pending = USE;
        *gain = chosen->has_gain ? chosen->gain : *gain;
        return true;
    }
    // One that is for other loads goes; one without a range stays.
    char name[AKA_HP_NAME_BYTES];
    aka_hp_sound_name(name, sizeof(name));
    const aka_hp_profile_t *current = aka_hp_list_find(list, name);
    if (current != NULL && current->ohm_max > 0.0f) {
        pending = OFF;
    }
    return true;
}

bool aka_hp_port_profile_louder(void)
{
    return pending != NOTHING && aka_hp_sound_louder(pending == USE ? &found : NULL);
}

void aka_hp_port_profile_apply(void)
{
    if (pending == NOTHING) {
        return;
    }
    const bool paused = aka_hp_port_pause(); // the change is made in silence
    if (pending == USE) {
        aka_hp_sound_use(&found);
    } else if (pending == OFF) {
        aka_hp_sound_off();
    }
    pending = NOTHING;
    if (paused) {
        aka_hp_port_resume();
    }
}

static esp_err_t fail(char *why, size_t size, const char *reason)
{
    snprintf(why, size, "%s", reason);
    return ESP_FAIL;
}

static void remember_pick(const char *name)
{
    static char next[AKA_SETTING_TEXT_MAX];
    aka_hp_prefer(read_preferred(), name, next, sizeof(next));
    const esp_err_t err = aka_settings_set_str("hp_pref", next);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pick not saved rc=%s", esp_err_to_name(err));
    }
}

static esp_err_t use(aka_hp_logic_t *hp, const char *name, char *why, size_t why_size)
{
    const esp_err_t err = read_profiles();
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return fail(why, why_size, "profiles.json cannot be read");
    }
    const aka_hp_profile_t *profile = aka_hp_list_find(list, name);
    if (profile == NULL) {
        return fail(why, why_size, "no such profile");
    }
    const bool fits = hp->measured && aka_hp_range_contains(profile, hp->ohm);
    const bool paused = aka_hp_port_pause(); // the change is made in silence
    aka_hp_sound_use(profile);
    if (fits) {
        remember_pick(name);
    }
    aka_hp_logic_profile_gain(hp, fits && profile->has_gain, profile->gain);
    if (paused) {
        aka_hp_port_resume();
    }
    printf("profile: %s\n", name);
    return ESP_OK;
}

static esp_err_t off(aka_hp_logic_t *hp)
{
    const bool paused = aka_hp_port_pause();
    aka_hp_sound_off();
    aka_hp_logic_profile_gain(hp, false, AKA_CS43131_GAIN_LOW);
    if (paused) {
        aka_hp_port_resume();
    }
    printf("profile: off\n");
    return ESP_OK;
}

static void print_profile(const aka_hp_profile_t *profile, const char *in_force)
{
    printf("profile: %c %s", strcmp(profile->name, in_force) == 0 ? '*' : ' ', profile->name);
    if (profile->ohm_max > 0.0f) {
        printf(" impedance=%g-%g", (double)profile->ohm_min, (double)profile->ohm_max);
    }
    if (profile->has_gain) {
        printf(" gain=%s", aka_hp_gain_name(profile->gain));
    }
    printf(" bands=%u preamp=%.1f\n", (unsigned)profile->bands, (double)profile->preamp_db);
}

static esp_err_t show_list(char *why, size_t why_size)
{
    const esp_err_t err = read_profiles();
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return fail(why, why_size, "profiles.json cannot be read");
    }
    char name[AKA_HP_NAME_BYTES];
    aka_hp_sound_name(name, sizeof(name));
    for (size_t i = 0; i < list->count; i++) {
        print_profile(&list->item[i], name);
    }
    printf("profile: %u in the list\n", (unsigned)list->count);
    return ESP_OK;
}

// The list to import into. A file that cannot be read, or not all of it, is not
// written over.
static esp_err_t list_for_import(char *why, size_t why_size)
{
    if (!aka_sd_is_mounted()) {
        return fail(why, why_size, "no card");
    }
    const esp_err_t err = read_profiles();
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return fail(why, why_size, "profiles.json cannot be read");
    }
    if (list->lossy) {
        return fail(why, why_size, "fix profiles.json first: entries would be lost");
    }
    return ESP_OK;
}

static esp_err_t save(char *why, size_t why_size)
{
    const esp_err_t err = aka_hp_store_save(AKA_HP_PROFILES_FILE, list);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save rc=%s", esp_err_to_name(err));
        return fail(why, why_size, "profiles.json not written");
    }
    return ESP_OK;
}

static esp_err_t import_one(const char *path, char *why, size_t why_size)
{
    esp_err_t err = list_for_import(why, why_size);
    if (err != ESP_OK) {
        return err;
    }
    err = aka_hp_store_import_file(path, list);
    if (err != ESP_OK) {
        return fail(why, why_size, esp_err_to_name(err));
    }
    err = save(why, why_size);
    if (err == ESP_OK) {
        char name[AKA_HP_NAME_BYTES] = "";
        (void)aka_hp_name_of_path(path, name, sizeof(name));
        printf("profile: imported %s\n", name);
    }
    return err;
}

esp_err_t aka_hp_command_import_all(aka_hp_import_t *result, char *why, size_t why_size)
{
    *result = (aka_hp_import_t){0};
    esp_err_t err = list_for_import(why, why_size);
    if (err != ESP_OK) {
        return err;
    }
    err = aka_hp_store_import_dir(AKA_HP_IMPORT_DIR, list, result);
    if (err != ESP_OK) {
        return fail(why, why_size, "no folder " AKA_HP_IMPORT_DIR);
    }
    ESP_LOGI(TAG, "imported=%u failed=%u", (unsigned)result->imported, (unsigned)result->failed);
    return result->imported > 0 ? save(why, why_size) : ESP_OK;
}

static void status(const aka_hp_logic_t *hp)
{
    aka_cs43131_gain_t gain = AKA_CS43131_GAIN_LOW;
    if (!aka_hp_port_gain_now(&gain)) {
        gain = AKA_CS43131_GAIN_LOW; // off: what it gets first when it comes up
    }
    printf("hp: present=%d ohm=%.0f gain=%s\n", hp->state != AKA_HP_OUT ? 1 : 0, (double)hp->ohm,
           aka_hp_gain_name(gain));
}

esp_err_t aka_hp_command(aka_hp_logic_t *hp, aka_hp_cmd_t cmd, const char *arg, uint32_t now_ms,
                         char *why, size_t why_size)
{
    aka_hp_import_t result;
    switch (cmd) {
    case AKA_HP_CMD_STATUS:
        status(hp);
        return ESP_OK;
    case AKA_HP_CMD_MEASURE:
        if (!aka_hp_logic_measure(hp, now_ms)) {
            return fail(why, why_size, "nothing plugged in");
        }
        status(hp);
        return ESP_OK;
    case AKA_HP_CMD_LIST:
        return show_list(why, why_size);
    case AKA_HP_CMD_USE:
        return use(hp, arg, why, why_size);
    case AKA_HP_CMD_OFF:
        return off(hp);
    case AKA_HP_CMD_IMPORT:
        return import_one(arg, why, why_size);
    case AKA_HP_CMD_IMPORT_ALL: {
        const esp_err_t err = aka_hp_command_import_all(&result, why, why_size);
        if (err == ESP_OK) {
            printf("profile: imported %u failed %u\n", (unsigned)result.imported,
                   (unsigned)result.failed);
        }
        return err;
    }
    default:
        return ESP_ERR_INVALID_ARG;
    }
}
