// The order of every change is the point of this file: a raise of the gain comes
// after the volume is down, a fall of the gain comes first, and whatever is in
// doubt ends at low gain.
#include <stdio.h>

#include "aka_hp_logic.h"
#include "aka_hp_measure.h"
#include "aka_hp_port.h"
#include "esp_log.h"

#define TOAST_BYTES 32

static const char *TAG = "hp";

aka_hp_logic_t aka_hp_logic_start(void)
{
    return (aka_hp_logic_t){.toast_owed = true};
}

static aka_cs43131_gain_t chosen_gain(const aka_hp_logic_t *hp)
{
    return aka_hp_port_auto() ? hp->auto_gain : aka_hp_port_manual_gain();
}

// The gain Auto picks for the load, and whether the profiles could be read: a
// profile that cannot be is a doubt like any other.
static bool pick(aka_hp_logic_t *hp)
{
    hp->auto_gain = aka_hp_gain_for_ohm(hp->ohm);
    if (!aka_hp_port_auto() || aka_hp_port_profile_find(hp->ohm, &hp->auto_gain)) {
        return true;
    }
    ESP_LOGW(TAG, "profiles unreadable");
    hp->auto_gain = AKA_CS43131_GAIN_LOW;
    return false;
}

// What the DAC may be at, at most, in this state.
static aka_cs43131_gain_t target_gain(const aka_hp_logic_t *hp)
{
    return hp->state == AKA_HP_IN && hp->measured ? chosen_gain(hp) : AKA_CS43131_GAIN_LOW;
}

static void set_gain(aka_cs43131_gain_t gain)
{
    const esp_err_t err = aka_hp_port_set_gain(gain);
    if (err == ESP_OK) {
        return;
    }
    ESP_LOGW(TAG, "gain not set rc=%s", esp_err_to_name(err));
    if (gain != AKA_CS43131_GAIN_LOW) {
        (void)aka_hp_port_set_gain(AKA_CS43131_GAIN_LOW); // tried again by the next poll
    }
}

// Brings a DAC that is above the target down to it. Never raises.
static void hold_down(const aka_hp_logic_t *hp)
{
    const aka_cs43131_gain_t target = target_gain(hp);
    aka_cs43131_gain_t now = AKA_CS43131_GAIN_LOW;
    if (aka_hp_port_gain_now(&now) && now > target) {
        set_gain(target);
    }
}

// Written even when it is low enough already: the console may have set the DAC
// itself to something else. false: the DAC may be above the safe start level.
static bool volume_down(void)
{
    const int safe = aka_hp_port_start_volume();
    const int volume = aka_hp_port_volume();
    const esp_err_t err = aka_hp_port_set_volume(volume < safe ? volume : safe);
    if (err == ESP_OK) {
        return true;
    }
    ESP_LOGW(TAG, "volume not lowered rc=%s", esp_err_to_name(err));
    aka_cs43131_gain_t gain = AKA_CS43131_GAIN_LOW;
    return volume <= safe && !aka_hp_port_gain_now(&gain); // off: nothing to lower
}

// New headphones: the gain for them, with the volume at the safe level. Returns
// the gain asked for, which stays low if the volume would not go down.
static aka_cs43131_gain_t apply_new(aka_cs43131_gain_t gain)
{
    aka_cs43131_gain_t now = AKA_CS43131_GAIN_LOW;
    const bool raise = !aka_hp_port_gain_now(&now) || gain > now;
    if (!raise) {
        set_gain(gain);
        (void)volume_down();
        return gain;
    }
    const aka_cs43131_gain_t raised = volume_down() ? gain : AKA_CS43131_GAIN_LOW;
    set_gain(raised);
    return raised;
}

static void pause_if_playing(aka_hp_logic_t *hp)
{
    if (aka_hp_port_pause()) {
        hp->owes_resume = true;
    }
}

static void resume_if_owed(aka_hp_logic_t *hp)
{
    if (hp->owes_resume) {
        hp->owes_resume = false;
        aka_hp_port_resume();
    }
}

// A plug that had been measured is gone for good: playback stays paused. One
// pulled while it was still settling may only be bouncing, so what we paused is
// remembered for a moment (see poll_out).
static void forget_plug(aka_hp_logic_t *hp, uint32_t now_ms)
{
    ESP_LOGI(TAG, "unplugged");
    hp->state = AKA_HP_OUT;
    hp->unchecked = false;
    hp->unproven = false;
    hp->measured = false;
    hp->ohm = 0.0f;
    hp->recheck = false;
    hp->unknown = false;
    hp->toast_owed = true;
    hp->since_ms = now_ms;
    set_gain(AKA_CS43131_GAIN_LOW);
}

static void removed(aka_hp_logic_t *hp, uint32_t now_ms)
{
    const bool was_in = hp->state == AKA_HP_IN || hp->recheck;
    forget_plug(hp, now_ms);
    if (was_in) {
        (void)aka_hp_port_pause();
        hp->owes_resume = false;
    }
}

static void settle(aka_hp_logic_t *hp, uint32_t now_ms)
{
    hp->state = AKA_HP_SETTLING;
    hp->since_ms = now_ms;
    hp->unknown = false;
    pause_if_playing(hp); // first, so that it fades out
    set_gain(AKA_CS43131_GAIN_LOW);
    if (!hp->recheck) {
        (void)volume_down();
    }
}

static void accept(aka_hp_logic_t *hp, float ohm)
{
    float unused = 0.0f;
    // The same headphones measured again keep the volume they were set to.
    bool same = hp->recheck && hp->measured && aka_hp_readings_agree(hp->ohm, ohm, &unused);
    hp->state = AKA_HP_IN;
    hp->unchecked = false;
    hp->unproven = false;
    hp->measured = true;
    hp->ohm = ohm;
    hp->recheck = false;
    const bool readable = pick(hp);
    const aka_cs43131_gain_t gain = readable ? chosen_gain(hp) : AKA_CS43131_GAIN_LOW;
    // A gain above the one the volume was set for is new again.
    same = same && readable && gain <= hp->given;
    if (same) {
        aka_hp_port_lift();
        set_gain(gain);
        hp->given = gain;
    } else {
        if (volume_down()) { // before the cap comes off; else it stays on
            aka_hp_port_lift();
        }
        hp->given = apply_new(gain);
    }
    ESP_LOGI(TAG, "plugged ohm=%.1f gain=%s", (double)ohm, aka_hp_gain_name(gain));
    if (same) {
        return;
    }
    static const char *const SHOWN[] = {"LOW", "MID", "HIGH"};
    char text[TOAST_BYTES];
    snprintf(text, sizeof(text), "%.0f ohm %s", (double)ohm, SHOWN[gain]);
    aka_hp_port_toast(text);
    if (aka_hp_port_auto() && readable) {
        aka_hp_port_profile_apply();
    }
}

static void reject(aka_hp_logic_t *hp)
{
    hp->state = AKA_HP_IN;
    hp->unchecked = false;
    hp->unproven = false;
    hp->measured = false;
    hp->ohm = 0.0f;
    hp->recheck = false;
    set_gain(AKA_CS43131_GAIN_LOW);
    if (volume_down()) { // looked at: at low gain the volume is the user's again
        aka_hp_port_lift();
    }
    ESP_LOGW(TAG, "measure failed");
    aka_hp_port_toast("Measure failed LOW");
}

// Two readings that have to agree.
static bool read_load(float *ohm)
{
    float first = 0.0f;
    float second = 0.0f;
    const esp_err_t first_err = aka_hp_port_measure_load(&first);
    const esp_err_t second_err = aka_hp_port_measure_load(&second);
    if (first_err == ESP_OK && second_err == ESP_OK &&
        aka_hp_readings_agree(first, second, ohm)) {
        return true;
    }
    ESP_LOGD(TAG, "readings %.1f %.1f rc=%s,%s", (double)first, (double)second,
             esp_err_to_name(first_err), esp_err_to_name(second_err));
    return false;
}

// Two readings, then gain and profile, then the playback goes on.
static void measure(aka_hp_logic_t *hp, uint32_t now_ms)
{
    pause_if_playing(hp);
    float ohm = 0.0f;
    const bool good = read_load(&ohm);
    const aka_hp_read_t after = aka_hp_port_read();
    if (after == AKA_HP_READ_ABSENT) {
        removed(hp, now_ms);
        return;
    }
    if (after != AKA_HP_READ_PRESENT) { // cannot tell: wait for it again
        hp->state = AKA_HP_SETTLING;
        hp->unknown = true;
        hp->unknown_ms = now_ms;
        set_gain(AKA_CS43131_GAIN_LOW);
        return;
    }
    if (good) {
        accept(hp, ohm);
    } else {
        reject(hp);
    }
    resume_if_owed(hp);
}

static void poll_out(aka_hp_logic_t *hp, aka_hp_read_t read, uint32_t now_ms)
{
    if (read == AKA_HP_READ_PRESENT) {
        settle(hp, now_ms);
        return;
    }
    // Longer out than a bounce: what was paused for this plug stays paused.
    if (hp->owes_resume && now_ms - hp->since_ms >= AKA_HP_STABLE_MS) {
        hp->owes_resume = false;
    }
    if (read != AKA_HP_READ_ABSENT) {
        return;
    }
    if (!aka_hp_port_playing()) {
        hp->toast_owed = true;
    } else if (hp->toast_owed) {
        hp->toast_owed = false;
        aka_hp_port_toast("No headphones");
    }
}

// A reading that says neither lasts only as long as the debounce; longer is
// taken as a removal.
static void poll_unknown(aka_hp_logic_t *hp, uint32_t now_ms)
{
    if (!hp->unknown) {
        hp->unknown = true;
        hp->unknown_ms = now_ms;
    } else if (now_ms - hp->unknown_ms >= AKA_HP_UNKNOWN_MS) {
        removed(hp, now_ms);
    }
}

static void poll_plugged(aka_hp_logic_t *hp, aka_hp_read_t read, uint32_t now_ms)
{
    if (read == AKA_HP_READ_ABSENT) {
        removed(hp, now_ms);
        return;
    }
    if (read == AKA_HP_READ_UNKNOWN) {
        poll_unknown(hp, now_ms);
        return;
    }
    if (hp->unknown && hp->state == AKA_HP_SETTLING) {
        hp->since_ms = now_ms; // the presence was broken
    }
    hp->unknown = false;
    if (hp->state != AKA_HP_SETTLING) {
        return;
    }
    pause_if_playing(hp); // no sound before the measurement is applied
    if (now_ms - hp->since_ms >= AKA_HP_STABLE_MS) {
        measure(hp, now_ms);
    }
}

// A power-up that a wake deals with is no news to the next poll.
static void powered_up_known(aka_hp_logic_t *hp)
{
    hp->dac_was_off = false;
    hp->power_ups = aka_hp_port_power_ups();
}

// The DAC lost power: the headphones may have been changed meanwhile.
static void dac_is_back(aka_hp_logic_t *hp, uint32_t now_ms)
{
    hp->dac_was_off = false;
    if (hp->state == AKA_HP_OUT) {
        return;
    }
    hp->recheck = hp->recheck || hp->state == AKA_HP_IN;
    hp->state = AKA_HP_SETTLING;
    hp->since_ms = now_ms;
    hp->unknown = false;
}

// After a power-up the DAC says neither until its debounce has passed. A plug
// may be going in right now: as a new one, it has to stay in before it is
// measured (FR-1).
static aka_hp_read_t wait_for_plug(void)
{
    aka_hp_read_t read = aka_hp_port_read();
    uint32_t stayed = 0;
    for (uint32_t waited = 0; read != AKA_HP_READ_ABSENT; waited += AKA_HP_WAKE_STEP_MS) {
        if (read == AKA_HP_READ_PRESENT && stayed >= AKA_HP_STABLE_MS) {
            return read;
        }
        if (waited >= AKA_HP_PLUG_MS) {
            return AKA_HP_READ_UNKNOWN; // never says, or never stays
        }
        aka_hp_port_wait_ms(AKA_HP_WAKE_STEP_MS);
        read = aka_hp_port_read();
        stayed = read == AKA_HP_READ_PRESENT ? stayed + AKA_HP_WAKE_STEP_MS : 0;
    }
    return read;
}

// The plug never left: what it was given goes back on, nothing is measured.
static void keep_plug(aka_hp_logic_t *hp)
{
    const aka_cs43131_gain_t gain = target_gain(hp);
    aka_hp_port_lift(); // the same plug: what it had comes back
    if (gain > hp->given) {
        hp->given = apply_new(gain);
    } else {
        set_gain(gain);
    }
    ESP_LOGI(TAG, "wake: same headphones, gain=%s", aka_hp_gain_name(gain));
}

// The playback is waiting for this: nothing is paused or resumed here.
void aka_hp_logic_wake(aka_hp_logic_t *hp, bool same_plug, uint32_t now_ms)
{
    powered_up_known(hp);
    hp->owes_resume = false; // whoever woke the DAC decides what plays
    if (same_plug && hp->state == AKA_HP_IN && !hp->unchecked) {
        keep_plug(hp);
        return;
    }
    set_gain(AKA_CS43131_GAIN_LOW);
    const aka_hp_read_t read = wait_for_plug();
    if (read == AKA_HP_READ_ABSENT) {
        ESP_LOGI(TAG, "wake: no headphones");
        if (hp->state != AKA_HP_OUT) {
            forget_plug(hp, now_ms);
        }
        return;
    }
    ESP_LOGI(TAG, "wake: headphones may have changed, measuring before any sound");
    // Whatever was known is void: they get the safe volume like new ones.
    hp->state = AKA_HP_SETTLING;
    hp->measured = false;
    hp->recheck = false;
    hp->unknown = false;
    float ohm = 0.0f;
    const bool good = read == AKA_HP_READ_PRESENT && read_load(&ohm);
    if (aka_hp_port_read() == AKA_HP_READ_ABSENT) {
        forget_plug(hp, now_ms); // pulled meanwhile
    } else if (good) {
        accept(hp, ohm);
    } else {
        reject(hp);
    }
}

// Sound may be running: nothing here pauses it, and a plug that is in is taken
// as dealt with, at low gain, until the next wake or plug-in measures it.
void aka_hp_logic_wake_missed(aka_hp_logic_t *hp, uint32_t now_ms)
{
    powered_up_known(hp);
    hp->owes_resume = false;
    hp->given = AKA_CS43131_GAIN_LOW;
    set_gain(AKA_CS43131_GAIN_LOW);
    if (aka_hp_port_read() == AKA_HP_READ_ABSENT) {
        if (hp->state != AKA_HP_OUT) {
            forget_plug(hp, now_ms);
        }
        return;
    }
    hp->state = AKA_HP_IN;
    hp->measured = false;
    hp->ohm = 0.0f;
    hp->recheck = false;
    hp->unknown = false;
    hp->unchecked = true;
}

bool aka_hp_logic_catch_up(aka_hp_logic_t *hp, uint32_t now_ms)
{
    if (aka_hp_port_waking() || !aka_hp_port_wake_missed()) {
        return false;
    }
    aka_hp_logic_wake_missed(hp, now_ms);
    return true;
}

void aka_hp_logic_poll(aka_hp_logic_t *hp, uint32_t now_ms)
{
    const aka_hp_read_t read = aka_hp_port_read();
    // A wake is being sorted out; aka_hp_logic_wake() has the say. Asked after
    // the read, so that a DAC that has just come up is never taken for one here.
    if (aka_hp_port_waking()) {
        return;
    }
    // Before anything that pauses: sound may be running since that wake.
    if (aka_hp_logic_catch_up(hp, now_ms)) {
        return;
    }
    // Off and on again between two polls: as if it had been seen off.
    if (aka_hp_port_power_ups() != hp->power_ups) {
        hp->power_ups = aka_hp_port_power_ups();
        hp->dac_was_off = true;
    }
    if (read == AKA_HP_READ_OFF) {
        if (!hp->dac_was_off) {
            hp->dac_was_off = true;
            // While off this only records the gain for the next stream.
            (void)aka_hp_port_set_gain(AKA_CS43131_GAIN_LOW);
        }
        return;
    }
    if (hp->dac_was_off) {
        dac_is_back(hp, now_ms);
    }
    hold_down(hp);
    if (hp->state == AKA_HP_OUT) {
        poll_out(hp, read, now_ms);
    } else {
        poll_plugged(hp, read, now_ms);
    }
}

void aka_hp_logic_stalled(aka_hp_logic_t *hp)
{
    aka_cs43131_gain_t gain = AKA_CS43131_GAIN_LOW;
    // With the DAC off or in standby, the chip does the watching.
    if (hp->state != AKA_HP_OUT && aka_hp_port_gain_now(&gain)) {
        hp->unproven = true;
    }
}

bool aka_hp_logic_measure(aka_hp_logic_t *hp, uint32_t now_ms)
{
    if (hp->state != AKA_HP_IN || hp->dac_was_off) {
        return false;
    }
    hp->recheck = true;
    measure(hp, now_ms);
    return true;
}

aka_cs43131_gain_t aka_hp_logic_auto_off_gain(const aka_hp_logic_t *hp)
{
    return hp->state == AKA_HP_IN && hp->measured ? hp->auto_gain : AKA_CS43131_GAIN_LOW;
}

aka_cs43131_gain_t aka_hp_logic_shown_gain(const aka_hp_logic_t *hp, aka_cs43131_gain_t on_dac)
{
    const aka_cs43131_gain_t picked = aka_hp_logic_auto_off_gain(hp);
    return picked < on_dac ? picked : on_dac;
}

void aka_hp_logic_settings_changed(aka_hp_logic_t *hp)
{
    if (hp->state != AKA_HP_IN || !hp->measured) {
        hold_down(hp);
        return;
    }
    if (!aka_hp_port_auto()) {
        hp->given = aka_hp_port_manual_gain(); // the user named this gain
        set_gain(hp->given);
        return;
    }
    const bool readable = pick(hp);
    // In silence: a higher gain must not meet the old equaliser and preamp.
    const bool paused = aka_hp_port_pause();
    aka_cs43131_gain_t now = AKA_CS43131_GAIN_LOW;
    const bool raise = !aka_hp_port_gain_now(&now) || hp->auto_gain > now;
    if (!raise) {
        set_gain(hp->auto_gain);
        hp->given = hp->auto_gain;
    }
    // A profile that goes takes its preamp with it: the volume comes down first.
    if (readable && (!aka_hp_port_profile_louder() || volume_down())) {
        aka_hp_port_profile_apply();
    }
    if (raise) {
        hp->given = apply_new(hp->auto_gain); // Auto picks it: volume down first
    }
    if (paused) {
        aka_hp_port_resume();
    }
}

void aka_hp_logic_profile_gain(aka_hp_logic_t *hp, bool has_gain, aka_cs43131_gain_t gain)
{
    if (hp->state != AKA_HP_IN || !hp->measured || !aka_hp_port_auto()) {
        return;
    }
    hp->auto_gain = has_gain ? gain : aka_hp_gain_for_ohm(hp->ohm);
    aka_cs43131_gain_t now = AKA_CS43131_GAIN_LOW;
    if (!aka_hp_port_gain_now(&now) || hp->auto_gain > now) {
        hp->given = apply_new(hp->auto_gain);
    } else {
        set_gain(hp->auto_gain);
        hp->given = hp->auto_gain;
    }
}
