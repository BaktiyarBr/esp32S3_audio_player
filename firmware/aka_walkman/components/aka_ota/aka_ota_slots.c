// The otadata state machine and the boot decision.
#include <string.h>

#include "aka_ota_slots.h"

#define ERASED_WORD 0xFFFFFFFFu
#define CRC_POLY 0xEDB88320u
#define ASIDE_LABEL "aka:aside"

// MX1 alone pulls the ladder to 0.52 of the supply (11 k under 10 k), both keys
// of the ladder to 0.41, MX2 alone to 0.64, none to 1.0.
#define MX1_MIN 490
#define MX1_MAX 560
#define MX1_SPREAD 20
#define MX1_MIN_SAMPLES 4

_Static_assert(sizeof(aka_otadata_entry_t) == 32, "otadata entry layout");

// The bootloader's checksum: esp_rom_crc32_le(UINT32_MAX, &seq, 4).
uint32_t aka_otadata_crc(uint32_t seq)
{
    uint32_t crc = 0;
    for (int byte = 0; byte < 4; byte++) {
        crc ^= (seq >> (8 * byte)) & 0xFF;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1) != 0 ? (crc >> 1) ^ CRC_POLY : crc >> 1;
        }
    }
    return ~crc;
}

static bool readable(const aka_otadata_entry_t *entry)
{
    return entry->seq != ERASED_WORD && entry->seq != 0 && entry->crc == aka_otadata_crc(entry->seq);
}

static bool bootable(const aka_otadata_entry_t *entry)
{
    return readable(entry) && entry->state != AKA_OTA_STATE_INVALID &&
           entry->state != AKA_OTA_STATE_ABORTED;
}

static int slot_of(const aka_otadata_entry_t *entry)
{
    return (int)((entry->seq - 1) % AKA_OTA_SLOTS);
}

int aka_otadata_active(const aka_otadata_t *data)
{
    int active = -1;
    for (int i = 0; i < AKA_OTADATA_ENTRIES; i++) {
        if (bootable(&data->entry[i]) &&
            (active < 0 || data->entry[i].seq > data->entry[active].seq)) {
            active = i;
        }
    }
    return active;
}

int aka_otadata_boot_slot(const aka_otadata_t *data)
{
    const int active = aka_otadata_active(data);
    return active < 0 ? AKA_OTA_SLOT_NONE : slot_of(&data->entry[active]);
}

static void add_change(aka_otadata_changes_t *changes, int index, aka_otadata_entry_t entry)
{
    changes->index[changes->count] = index;
    changes->entry[changes->count] = entry;
    changes->count++;
}

static aka_otadata_entry_t with_state(aka_otadata_entry_t entry, uint32_t state)
{
    entry.state = state;
    return entry;
}

// The first sequence number above `floor` that selects `slot`.
static uint32_t seq_after(uint32_t floor, int slot)
{
    const uint32_t seq = floor + 1;
    return (int)((seq - 1) % AKA_OTA_SLOTS) == slot ? seq : seq + 1;
}

static aka_otadata_entry_t make_entry(uint32_t seq, uint32_t state)
{
    aka_otadata_entry_t entry = {.seq = seq, .state = state, .crc = aka_otadata_crc(seq)};
    memset(entry.label, 0xFF, sizeof(entry.label));
    return entry;
}

// The newest bootable entry that selects `slot`, or -1.
static int newest_for(const aka_otadata_t *data, int slot)
{
    int found = -1;
    for (int i = 0; i < AKA_OTADATA_ENTRIES; i++) {
        if (bootable(&data->entry[i]) && slot_of(&data->entry[i]) == slot &&
            (found < 0 || data->entry[i].seq > data->entry[found].seq)) {
            found = i;
        }
    }
    return found;
}

int aka_otadata_keep_slot(const aka_otadata_t *data, int running,
                          const bool loadable[AKA_OTA_SLOTS])
{
    if (running != AKA_OTA_SLOT_NONE) {
        return running;
    }
    const int selected = aka_otadata_boot_slot(data);
    if (selected != AKA_OTA_SLOT_NONE && loadable[selected]) {
        return selected;
    }
    for (int slot = 0; slot < AKA_OTA_SLOTS; slot++) {
        if (loadable[slot]) {
            return slot;
        }
    }
    return AKA_OTA_SLOT_NONE;
}

aka_otadata_changes_t aka_otadata_activate(const aka_otadata_t *data, int slot, int keep)
{
    aka_otadata_changes_t changes = {0};
    if (slot < 0 || slot >= AKA_OTA_SLOTS || slot == keep) {
        return changes;
    }
    const int active = aka_otadata_active(data);
    uint32_t newest = active >= 0 ? data->entry[active].seq : 0;
    const int spare = active >= 0 ? 1 - active : 0;
    if (keep == AKA_OTA_SLOT_NONE) {
        add_change(&changes, spare, make_entry(seq_after(newest, slot), AKA_OTA_STATE_NEW));
        // Neither slot loads, so another entry is no way back. Left alone, the
        // bootloader would follow it after a failed trial and, finding its slot
        // unloadable, start the new image again, off trial.
        const aka_otadata_entry_t *other = &data->entry[1 - spare];
        if (bootable(other)) {
            add_change(&changes, 1 - spare, with_state(*other, AKA_OTA_STATE_INVALID));
        }
        return changes;
    }
    int way_back = newest_for(data, keep);
    if (way_back < 0) {
        // Nothing selects the image to go back to: record it first.
        way_back = spare;
        newest = seq_after(newest, keep);
        add_change(&changes, way_back, make_entry(newest, AKA_OTA_STATE_UNDEFINED));
    }
    add_change(&changes, 1 - way_back,
               make_entry(seq_after(newest, slot), AKA_OTA_STATE_NEW));
    return changes;
}

aka_otadata_changes_t aka_otadata_begin_trial(const aka_otadata_t *data, int running)
{
    aka_otadata_changes_t changes = {0};
    const int active = aka_otadata_active(data);
    if (active < 0 || running == AKA_OTA_SLOT_NONE) {
        return changes;
    }
    const aka_otadata_entry_t *entry = &data->entry[active];
    // PENDING: only a bootloader with ESP-IDF rollback writes it.
    if (slot_of(entry) == running &&
        (entry->state == AKA_OTA_STATE_NEW || entry->state == AKA_OTA_STATE_PENDING)) {
        add_change(&changes, active, with_state(*entry, AKA_OTA_STATE_ABORTED));
    }
    return changes;
}

aka_otadata_changes_t aka_otadata_confirm(const aka_otadata_t *data, int running)
{
    aka_otadata_changes_t changes = {0};
    int found = -1;
    for (int i = 0; i < AKA_OTADATA_ENTRIES; i++) {
        const aka_otadata_entry_t *entry = &data->entry[i];
        if (readable(entry) && entry->state == AKA_OTA_STATE_ABORTED &&
            slot_of(entry) == running && (found < 0 || entry->seq > data->entry[found].seq)) {
            found = i;
        }
    }
    if (found >= 0) {
        add_change(&changes, found, with_state(data->entry[found], AKA_OTA_STATE_VALID));
    }
    return changes;
}

static bool tried(const aka_otadata_entry_t *entry)
{
    return entry->state == AKA_OTA_STATE_ABORTED || entry->state == AKA_OTA_STATE_NEW ||
           entry->state == AKA_OTA_STATE_PENDING;
}

aka_otadata_changes_t aka_otadata_take_rollback(const aka_otadata_t *data, int running)
{
    aka_otadata_changes_t changes = {0};
    uint32_t running_seq = 0;
    for (int i = 0; i < AKA_OTADATA_ENTRIES; i++) {
        const aka_otadata_entry_t *entry = &data->entry[i];
        if (bootable(entry) && slot_of(entry) == running && entry->seq > running_seq) {
            running_seq = entry->seq;
        }
    }
    for (int i = 0; i < AKA_OTADATA_ENTRIES; i++) {
        const aka_otadata_entry_t *entry = &data->entry[i];
        if (readable(entry) && tried(entry) && slot_of(entry) != running &&
            entry->seq > running_seq) {
            add_change(&changes, i, with_state(*entry, AKA_OTA_STATE_INVALID));
        }
    }
    return changes;
}

// Fills `order` with the indexes of the entries by rising sequence number.
static void by_seq(const aka_otadata_t *data, int order[AKA_OTADATA_ENTRIES])
{
    const bool swapped = data->entry[1].seq < data->entry[0].seq;
    order[0] = swapped ? 1 : 0;
    order[1] = swapped ? 0 : 1;
}

static aka_otadata_entry_t set_aside_entry(aka_otadata_entry_t entry)
{
    entry.state = AKA_OTA_STATE_INVALID;
    memset(entry.label, 0, sizeof(entry.label));
    memcpy(entry.label, ASIDE_LABEL, sizeof(ASIDE_LABEL));
    return entry;
}

aka_otadata_changes_t aka_otadata_set_aside(const aka_otadata_t *data, int running)
{
    aka_otadata_changes_t changes = {0};
    // What comes back afterwards: the running image. On trial it has no
    // bootable entry, then it is the one a reset would go to.
    int source = newest_for(data, running);
    if (source < 0) {
        source = aka_otadata_active(data);
    }
    if (source < 0) {
        return changes; // nothing selects a slot: recovery starts as it is
    }
    const aka_otadata_entry_t aside = set_aside_entry(data->entry[source]);
    // Both sectors get it, the other one first. Whatever write a power cut hits,
    // here or in the restore, one sector still holds the entry.
    add_change(&changes, 1 - source, aside);
    add_change(&changes, source, aside);
    return changes;
}

aka_otadata_changes_t aka_otadata_restore(const aka_otadata_t *data)
{
    aka_otadata_changes_t changes = {0};
    int order[AKA_OTADATA_ENTRIES];
    by_seq(data, order);
    // Newest first, for the same reason as above.
    for (int i = AKA_OTADATA_ENTRIES - 1; i >= 0; i--) {
        const aka_otadata_entry_t *entry = &data->entry[order[i]];
        if (!readable(entry) || entry->state != AKA_OTA_STATE_INVALID ||
            memcmp(entry->label, ASIDE_LABEL, sizeof(ASIDE_LABEL)) != 0) {
            continue;
        }
        aka_otadata_entry_t back = with_state(*entry, AKA_OTA_STATE_UNDEFINED);
        memset(back.label, 0xFF, sizeof(back.label));
        add_change(&changes, order[i], back);
    }
    return changes;
}

aka_otadata_t aka_otadata_apply(aka_otadata_t data, const aka_otadata_changes_t *changes)
{
    for (int i = 0; i < changes->count; i++) {
        data.entry[changes->index[i]] = changes->entry[i];
    }
    return data;
}

aka_ota_boot_t aka_ota_boot_decision(bool mx1_held, bool any_slot_bootable)
{
    return mx1_held || !any_slot_bootable ? AKA_OTA_BOOT_RECOVERY : AKA_OTA_BOOT_MAIN;
}

bool aka_ota_mx1_held(const int *permille, int count)
{
    if (permille == NULL || count < MX1_MIN_SAMPLES) {
        return false;
    }
    int lowest = permille[0];
    int highest = permille[0];
    for (int i = 0; i < count; i++) {
        if (permille[i] < MX1_MIN || permille[i] > MX1_MAX) {
            return false;
        }
        lowest = permille[i] < lowest ? permille[i] : lowest;
        highest = permille[i] > highest ? permille[i] : highest;
    }
    return highest - lowest <= MX1_SPREAD;
}
