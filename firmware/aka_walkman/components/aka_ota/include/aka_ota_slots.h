// What the otadata partition says, and every change the firmware makes to it.
// Plain C, tested on the host. The board's bootloader is the stock one (no
// ESP-IDF rollback), which skips an entry whose state is INVALID or ABORTED.
// Both tricks here rest on that:
//
// - Trial: a freshly installed image (state NEW) marks its own entry ABORTED as
//   soon as it starts, and VALID once it has proven itself. A reset in between
//   makes the bootloader take the other entry: the previous slot.
// - Aside: to start the recovery (factory) app every entry is made INVALID and
//   labelled; recovery gives them back at once, so the next reset is a normal
//   one again.
//
// An image flashed over serial has the state UNDEFINED and is never on trial.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_OTADATA_ENTRIES 2
#define AKA_OTA_SLOTS 2
#define AKA_OTA_SLOT_NONE (-1) // e.g. the recovery app is running
#define AKA_OTADATA_LABEL_BYTES 20

// The values of esp_ota_img_states_t.
#define AKA_OTA_STATE_NEW 0x0u
#define AKA_OTA_STATE_PENDING 0x1u
#define AKA_OTA_STATE_VALID 0x2u
#define AKA_OTA_STATE_INVALID 0x3u
#define AKA_OTA_STATE_ABORTED 0x4u
#define AKA_OTA_STATE_UNDEFINED 0xFFFFFFFFu

// Same layout as esp_ota_select_entry_t.
typedef struct {
    uint32_t seq;
    uint8_t label[AKA_OTADATA_LABEL_BYTES];
    uint32_t state;
    uint32_t crc; // of seq only
} aka_otadata_entry_t;

typedef struct {
    aka_otadata_entry_t entry[AKA_OTADATA_ENTRIES];
} aka_otadata_t;

// Sectors to rewrite, in this order. A power cut between two of them must
// leave a state that boots something sensible.
typedef struct {
    int count;
    int index[AKA_OTADATA_ENTRIES];
    aka_otadata_entry_t entry[AKA_OTADATA_ENTRIES];
} aka_otadata_changes_t;

uint32_t aka_otadata_crc(uint32_t seq);
// The index of the entry the bootloader follows, or -1 (it starts recovery).
int aka_otadata_active(const aka_otadata_t *data);
// The slot (0 or 1) of the active entry, or AKA_OTA_SLOT_NONE.
int aka_otadata_boot_slot(const aka_otadata_t *data);

// The slot that must stay the way back while the other one is written: the
// running one. In the recovery app none runs; then it is a slot that holds a
// bootable image (`bootable`, per slot), the one otadata selects if it does.
// AKA_OTA_SLOT_NONE if neither slot does. It need not be the slot otadata
// selects: the bootloader passes over an image that it cannot load.
int aka_otadata_keep_slot(const aka_otadata_t *data, int running,
                          const bool bootable[AKA_OTA_SLOTS]);
// Make `slot` boot next, on trial, with `keep` (from aka_otadata_keep_slot) as
// what a reset during the trial goes back to. With AKA_OTA_SLOT_NONE it goes
// back to the recovery app.
aka_otadata_changes_t aka_otadata_activate(const aka_otadata_t *data, int slot, int keep);
// At the start of the image in `running`: if it is on trial, mark it so that a
// reset goes back.
aka_otadata_changes_t aka_otadata_begin_trial(const aka_otadata_t *data, int running);
// The image in `running` has proven itself.
aka_otadata_changes_t aka_otadata_confirm(const aka_otadata_t *data, int running);
// Changes, if a newer image was tried and did not stay: it is then recorded as
// handled, so this is reported once. count 0: no rollback.
aka_otadata_changes_t aka_otadata_take_rollback(const aka_otadata_t *data, int running);
// So that the bootloader starts the recovery app. A single entry is written
// twice, so that a power cut while it is rewritten cannot lose it. With two
// entries a cut in that moment can lose the newer one: the previous firmware
// then comes back.
aka_otadata_changes_t aka_otadata_set_aside(const aka_otadata_t *data);
// Undoes aka_otadata_set_aside(). count 0: nothing was aside.
aka_otadata_changes_t aka_otadata_restore(const aka_otadata_t *data);
// `data` after the changes, for the next decision and for the tests.
aka_otadata_t aka_otadata_apply(aka_otadata_t data, const aka_otadata_changes_t *changes);

// What to start, given the MX1 key at power-up and the slots.
typedef enum {
    AKA_OTA_BOOT_MAIN,
    AKA_OTA_BOOT_RECOVERY,
} aka_ota_boot_t;

aka_ota_boot_t aka_ota_boot_decision(bool mx1_held, bool any_slot_bootable);

// True only if every one of the `count` ladder samples (permille of the supply)
// is clearly "MX1 alone" and they agree. Anything doubtful: false.
bool aka_ota_mx1_held(const int *permille, int count);
