// See spk_engine.h and include/aka_spoken.h. Writes to the card happen here, in
// the component's own task, never in one that carries audio.
#include "spk_engine.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_player.h"
#include "aka_spoken.h"
#include "esp_log.h"
#include "spk_chain.h"
#include "spk_chapters.h"
#include "spk_path.h"
#include "spk_port.h"
#include "spk_store.h"

_Static_assert(SPK_PATH_BYTES >= AKA_QUEUE_PATH_MAX, "a queued path does not fit");

#define TAG "spoken"
#define SETTLE_MS 30       // until the player has published a new track
#define STARTED_MS 2000    // further in than this, someone else has sought
#define SPEED_TOLERANCE 0.001f
#define LOCAL_SOURCE "local"

static const float SPEEDS[] = {0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f};
#define SPEED_COUNT (sizeof(SPEEDS) / sizeof(SPEEDS[0]))

// What the player task last said. Behind SPK_LOCK_TOLD.
typedef struct {
    char path[AKA_SPOKEN_PATH_BYTES];
    uint32_t start_ms;
    uint32_t end_ms;
    uint32_t serial; // counts them
    uint32_t at_ms;
} told_t;

static told_t told;

// Behind SPK_LOCK_STATE.
static struct {
    const char *root;
    told_t track;    // the one being followed
    bool open;       // and it is a spoken file that is loaded
    uint64_t size;
    uint32_t position_ms; // in the file, as last seen
    uint32_t duration_ms; // of the file, 0 if unknown
    uint32_t saved_ms;
    uint32_t saved_at;
    uint32_t now_ms;
    bool held;            // the boot is not over: aka_settings may still resume
    uint32_t boot_serial; // of the track it loaded, 0 if none
    bool going;           // a chapter outside the CUE entry: the file was started
    uint32_t go_ms;       // and is at this chapter, but is not followed yet
} engine;

// Too large for the small stacks of the tasks that get here (the UI's among
// them) and for internal memory: in PSRAM, one for all. Behind SPK_LOCK_STATE.
typedef struct {
    aka_session_info_t info; // as local() last read it
    aka_queue_entry_t entry;
    told_t next;
} scratch_t;

static scratch_t *scratch;

// Behind SPK_LOCK_VIEW.
static struct {
    spk_chapter_t *chapters;
    size_t count;
    uint32_t position_ms;
    bool active;
} view;

typedef void (*change_fn)(void);
static _Atomic(change_fn) changed;

void aka_spoken_on_change(void (*fn)(void))
{
    atomic_store(&changed, fn);
}

void spk_engine_bump(void)
{
    const change_fn fn = atomic_load(&changed);
    if (fn != NULL) {
        fn();
    }
}

void spk_engine_init(const char *root)
{
    engine.root = root;
    if (scratch == NULL) {
        scratch = spk_port_alloc(sizeof(*scratch));
    }
    if (scratch == NULL) {
        ESP_LOGE(TAG, "no memory, spoken mode is off");
    }
}

const char *spk_engine_root(void)
{
    return engine.root;
}

void spk_engine_told(const char *path)
{
    spk_port_lock(SPK_LOCK_TOLD);
    snprintf(told.path, sizeof(told.path), "%s", path);
    told.serial++;
    told.at_ms = (uint32_t)(spk_port_now_us() / 1000);
    spk_port_unlock(SPK_LOCK_TOLD);
}

// A told_t holds a whole path: copied into static memory, not onto a stack.
static void told_copy(told_t *out)
{
    spk_port_lock(SPK_LOCK_TOLD);
    *out = told;
    spk_port_unlock(SPK_LOCK_TOLD);
}

static uint32_t told_serial(void)
{
    spk_port_lock(SPK_LOCK_TOLD);
    const uint32_t serial = told.serial;
    spk_port_unlock(SPK_LOCK_TOLD);
    return serial;
}

// Whether the file that was started for a chapter is the one heard. State lock
// held.
static bool still_going(void)
{
    spk_port_lock(SPK_LOCK_TOLD);
    const bool there = engine.going && strcmp(told.path, engine.track.path) == 0;
    spk_port_unlock(SPK_LOCK_TOLD);
    return there;
}

// Where the entry that plays lies in its file: the part of a CUE sheet that the
// queue holds, else all of it.
static void find_entry(told_t *track)
{
    aka_queue_entry_t *const entry = &scratch->entry;
    const int at = aka_queue_current();
    if (at >= 0 && aka_queue_get((size_t)at, entry) == ESP_OK
        && strcmp(entry->path, track->path) == 0) {
        track->start_ms = entry->start_ms;
        track->end_ms = entry->end_ms;
    }
}

// The local player's now-playing information, NULL if it has no file loaded.
// State lock held; the next call overwrites it.
static const aka_session_info_t *local(void)
{
    if (scratch == NULL) {
        return NULL;
    }
    aka_session_info_t *const info = &scratch->info;
    return aka_session_info(info) == ESP_OK && strcmp(info->source, LOCAL_SOURCE) == 0
                   && info->state != AKA_SESSION_STOPPED
               ? info
               : NULL;
}

static void set_view(uint32_t position_ms, bool active)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const bool moved = spk_chapter_at(view.chapters, view.count, view.position_ms)
                           != spk_chapter_at(view.chapters, view.count, position_ms)
                       || view.active != active;
    view.position_ms = position_ms;
    view.active = active;
    spk_port_unlock(SPK_LOCK_VIEW);
    if (moved) {
        spk_engine_bump();
    }
}

static void set_chapters(spk_chapter_t *chapters, size_t count)
{
    spk_port_lock(SPK_LOCK_VIEW);
    spk_chapter_t *old = view.chapters;
    view.chapters = chapters;
    view.count = count;
    spk_port_unlock(SPK_LOCK_VIEW);
    spk_port_free(old);
    spk_engine_bump();
}

static void load_chapters(const char *path)
{
    spk_chapter_t *list = spk_port_alloc(SPK_CHAPTERS_MAX * sizeof(*list));
    const size_t count = list != NULL ? spk_chapters_read(path, list, SPK_CHAPTERS_MAX) : 0;
    set_chapters(list, count);
}

static uint64_t size_of(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 ? (uint64_t)info.st_size : 0;
}

// Writes where the followed file is.
static void save(void)
{
    const spk_pos_t pos = spk_pos_make(engine.size, engine.position_ms, engine.duration_ms);
    const esp_err_t err = spk_store_put(engine.root, engine.track.path, &pos);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "position not saved rc=%s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "saved pos_ms=%" PRIu32 " finished=%d", pos.position_ms, pos.finished);
    }
    engine.saved_ms = engine.position_ms;
    engine.saved_at = engine.now_ms;
}

// Takes the position of the followed track from the player. false: it is not
// loaded any more, or another one is already.
static bool sample(aka_session_state_t *state)
{
    const aka_session_info_t *info = local();
    if (info == NULL || told_serial() != engine.track.serial) {
        return false;
    }
    engine.position_ms = engine.track.start_ms + info->position_ms;
    // The end of a CUE entry that is not the last is not the end of the file.
    engine.duration_ms = engine.track.end_ms == 0 && info->duration_ms > 0
                             ? engine.track.start_ms + info->duration_ms
                             : 0;
    *state = info->state;
    set_view(engine.position_ms, true);
    return true;
}

static void close_track(void)
{
    if (engine.open && engine.position_ms != engine.saved_ms) {
        save();
    }
    engine.open = false;
    set_view(0, false);
}

static esp_err_t seek_to(uint32_t ms)
{
    spk_chain_reset(); // what the stretcher holds is from the old place
    const esp_err_t err = aka_player_seek(ms);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "seek ms=%" PRIu32 " rc=%s", ms, esp_err_to_name(err));
    }
    return err;
}

// Whether a resume at `ms` of the file belongs to the entry: past its start,
// and for a CUE entry that ends before the file does, not in its last 30 s
// (else it would be resumed there again and again when it repeats).
static bool resumable(const told_t *entry, uint32_t ms)
{
    return ms > entry->start_ms
           && (entry->end_ms == 0
               || (uint64_t)ms + SPK_FINISHED_MS - SPK_RESUME_REWIND_MS < entry->end_ms);
}

// Puts the right transform in for the loaded track. true: the speed stage is
// new, so what is buffered was made without it.
static bool set_stage(bool spoken)
{
    const bool want = spoken && spk_chain_speed() != 1.0f && spk_chain_rate_ok();
    if (want == spk_chain_installed()) {
        return false;
    }
    const esp_err_t err = want ? spk_chain_install(engine.root) : spk_chain_remove();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "transform rc=%s", esp_err_to_name(err));
        return false;
    }
    return want;
}

// Where the loaded file was left, in the file (0: at the start). false: nothing
// is remembered for it.
static bool left_at(const char *path, uint32_t *resume_ms)
{
    spk_pos_t stored;
    const bool found = spk_store_get(engine.root, path, engine.size, &stored) == ESP_OK;
    *resume_ms = found ? spk_pos_resume_ms(&stored) : 0;
    return found;
}

// Whether to seek to `resume_ms` of the file, `position_ms` into the entry that
// was just opened.
static bool wanted(const told_t *next, uint32_t resume_ms, uint32_t position_ms)
{
    // Not if the track is further in than it can have come by itself, twice as
    // fast as the clock: then somebody else has put it there.
    const uint32_t since = (uint32_t)(spk_port_now_us() / 1000) - next->at_ms;
    return position_ms < STARTED_MS + 2 * since && resumable(next, resume_ms)
           && resume_ms - next->start_ms > position_ms;
}

// Resumes a spoken file and puts its transform in. `there`: it has been put
// where it is wanted already.
static void place(const told_t *next, bool spoken, bool there)
{
    uint32_t resume_ms = 0;
    const bool found = spoken && left_at(next->path, &resume_ms);
    const bool restage = set_stage(spoken);
    const aka_session_info_t *info = local();
    if (info == NULL) {
        return;
    }
    bool resume = false;
    if (next->serial == engine.boot_serial && info->state == AKA_SESSION_PAUSED) {
        // aka_settings has loaded it at its own position. For a file that is
        // remembered here, this position replaces that one, forward or back.
        resume = found && (resume_ms == next->start_ms || resumable(next, resume_ms));
    } else if (!there) {
        resume = found && wanted(next, resume_ms, info->position_ms);
    }
    if (resume && seek_to(resume_ms - next->start_ms) == ESP_OK) {
        ESP_LOGI("play", "start resume file=%s pos_ms=%" PRIu32, next->path, resume_ms);
    } else if (restage) {
        (void)seek_to(info->position_ms);
    }
}

// A new track is heard. Reads the card: only for the component's own task.
static void open_track(const told_t *next)
{
    const bool there = engine.going && strcmp(next->path, engine.track.path) == 0;
    engine.going = false;
    close_track();
    engine.track = *next;
    find_entry(&engine.track);
    set_chapters(NULL, 0);
    const bool spoken = spk_path_spoken(engine.root, next->path);
    if (local() == NULL) {
        return;
    }
    engine.size = spoken ? size_of(next->path) : 0;
    place(&engine.track, spoken, there);
    engine.open = spoken && local() != NULL;
    aka_session_state_t state;
    if (engine.open && sample(&state)) {
        engine.saved_ms = engine.position_ms;
        engine.saved_at = engine.now_ms;
    }
    // Last: a long list takes a while to read.
    if (spoken) {
        load_chapters(next->path);
    }
}

static void follow(void)
{
    aka_session_state_t state;
    if (!engine.open) {
        return;
    }
    if (!sample(&state)) {
        if (told_serial() == engine.track.serial) {
            close_track(); // stopped
        }
        return;
    }
    const bool due = engine.now_ms - engine.saved_at >= SPK_SAVE_PERIOD_MS;
    if (engine.position_ms != engine.saved_ms && (state == AKA_SESSION_PAUSED || due)) {
        save();
    }
}

void spk_engine_tick(uint32_t now_ms)
{
    if (scratch == NULL) {
        return;
    }
    spk_port_lock(SPK_LOCK_STATE);
    engine.now_ms = now_ms;
    told_t *const next = &scratch->next;
    told_copy(next);
    if (engine.held) {
        // nothing is touched until the boot resume is over
    } else if (next->serial != engine.track.serial) {
        if (now_ms - next->at_ms >= SETTLE_MS) {
            open_track(next);
        }
    } else {
        follow();
    }
    spk_port_unlock(SPK_LOCK_STATE);
}

void spk_engine_hold(void)
{
    spk_port_lock(SPK_LOCK_STATE);
    engine.held = true;
    spk_port_unlock(SPK_LOCK_STATE);
}

void spk_engine_release(void)
{
    spk_port_lock(SPK_LOCK_STATE);
    engine.boot_serial = told_serial();
    engine.held = false;
    spk_port_unlock(SPK_LOCK_STATE);
}

void spk_engine_save(void)
{
    spk_port_lock(SPK_LOCK_STATE);
    aka_session_state_t state;
    if (engine.open) {
        (void)sample(&state);
        if (engine.position_ms != engine.saved_ms) {
            save();
        }
    }
    spk_port_unlock(SPK_LOCK_STATE);
}

void spk_engine_reset(void)
{
    set_chapters(NULL, 0);
    memset(&engine, 0, sizeof(engine));
    memset(&told, 0, sizeof(told));
    memset(&view, 0, sizeof(view));
    spk_chain_set_speed(1.0f);
    spk_chain_forget();
}

// ---------------- speed ----------------

float aka_spoken_speed(void)
{
    return spk_chain_speed();
}

// State lock held.
static bool speed_available(void)
{
    return local() == NULL || spk_chain_rate_ok();
}

bool aka_spoken_speed_available(void)
{
    spk_port_lock(SPK_LOCK_STATE);
    const bool available = speed_available();
    spk_port_unlock(SPK_LOCK_STATE);
    return available;
}

unsigned aka_spoken_cpu_pct(void)
{
    return spk_chain_cpu_pct();
}

esp_err_t aka_spoken_set_speed(float speed)
{
    size_t i = 0;
    while (i < SPEED_COUNT
           && !(speed > SPEEDS[i] - SPEED_TOLERANCE && speed < SPEEDS[i] + SPEED_TOLERANCE)) {
        i++;
    }
    if (i == SPEED_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    spk_port_lock(SPK_LOCK_STATE);
    esp_err_t err = ESP_OK;
    if (SPEEDS[i] != 1.0f && !speed_available()) {
        err = ESP_ERR_NOT_SUPPORTED;
    } else if (SPEEDS[i] != spk_chain_speed()) {
        spk_chain_set_speed(SPEEDS[i]);
        const aka_session_info_t *info = local();
        const bool spoken = info != NULL && engine.open
                            && told_serial() == engine.track.serial;
        if (spoken) {
            // Again from here: what is buffered is at the old speed, and the
            // position is only right for one speed.
            (void)set_stage(true);
            spk_chain_reset();
            (void)seek_to(info->position_ms);
        } else if (SPEEDS[i] == 1.0f) {
            (void)set_stage(false);
        }
    }
    spk_port_unlock(SPK_LOCK_STATE);
    return err;
}

float aka_spoken_next_speed(void)
{
    const float now = spk_chain_speed();
    for (size_t i = 0; i < SPEED_COUNT; i++) {
        if (SPEEDS[i] > now + SPEED_TOLERANCE) {
            return SPEEDS[i];
        }
    }
    return SPEEDS[0];
}

// ---------------- moving about ----------------

bool aka_spoken_active(void)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const bool active = view.active;
    spk_port_unlock(SPK_LOCK_VIEW);
    return active;
}

static esp_err_t skip_locked(int seconds)
{
    const aka_session_info_t *info = local();
    if (info == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    int64_t ms = (int64_t)info->position_ms + (int64_t)seconds * 1000;
    ms = ms < 0 ? 0 : ms;
    return seek_to(ms < UINT32_MAX ? (uint32_t)ms : UINT32_MAX);
}

esp_err_t aka_spoken_skip(int seconds)
{
    spk_port_lock(SPK_LOCK_STATE);
    const esp_err_t err = skip_locked(seconds);
    spk_port_unlock(SPK_LOCK_STATE);
    return err;
}

size_t aka_spoken_chapters(void)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const size_t count = view.count;
    spk_port_unlock(SPK_LOCK_VIEW);
    return count;
}

bool aka_spoken_chapter_get(size_t index, aka_spoken_chapter_t *out)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const bool there = index < view.count;
    if (there) {
        out->start_ms = view.chapters[index].start_ms;
        snprintf(out->title, sizeof(out->title), "%s", view.chapters[index].title);
    }
    spk_port_unlock(SPK_LOCK_VIEW);
    return there;
}

int aka_spoken_chapter_now(void)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const int at = spk_chapter_at(view.chapters, view.count, view.position_ms);
    spk_port_unlock(SPK_LOCK_VIEW);
    return at;
}

// To `start_ms` of the file. A CUE entry that does not reach there gives way to
// the whole file, which the task follows at its next tick. Runs in the caller's
// task, which may have little stack: nothing here reads the card.
static esp_err_t go_locked(uint32_t start_ms)
{
    const told_t *entry = &engine.track;
    if (!still_going()) {
        if (start_ms >= entry->start_ms && (entry->end_ms == 0 || start_ms < entry->end_ms)) {
            return seek_to(start_ms - entry->start_ms);
        }
        const esp_err_t err = aka_player_play(entry->path);
        if (err != ESP_OK) {
            return err;
        }
        engine.going = true;
    }
    engine.go_ms = start_ms;
    return seek_to(start_ms);
}

esp_err_t aka_spoken_chapter_go(size_t index)
{
    spk_port_lock(SPK_LOCK_STATE);
    aka_spoken_chapter_t chapter;
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (local() == NULL) {
        err = ESP_ERR_INVALID_STATE;
    } else if ((told_serial() == engine.track.serial || still_going())
               && aka_spoken_chapter_get(index, &chapter)) {
        err = go_locked(chapter.start_ms);
    }
    spk_port_unlock(SPK_LOCK_STATE);
    return err;
}

esp_err_t aka_spoken_chapter_step(int step)
{
    spk_port_lock(SPK_LOCK_STATE);
    const aka_session_info_t *info = local();
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (info != NULL) {
        const bool going = still_going();
        const bool followed = told_serial() == engine.track.serial;
        const uint32_t from = going ? engine.go_ms : engine.track.start_ms + info->position_ms;
        spk_port_lock(SPK_LOCK_VIEW);
        const bool chapters = view.count > 0 && (followed || going);
        const int to =
            chapters ? spk_chapter_step(view.chapters, view.count, from, step) : -1;
        const uint32_t start_ms = to >= 0 ? view.chapters[to].start_ms : 0;
        spk_port_unlock(SPK_LOCK_VIEW);
        if (!chapters) {
            err = skip_locked(step > 0 ? AKA_SPOKEN_SKIP_FORWARD_S : -AKA_SPOKEN_SKIP_BACK_S);
        } else {
            err = to >= 0 ? go_locked(start_ms) : ESP_OK; // no further one: stay
        }
    }
    spk_port_unlock(SPK_LOCK_STATE);
    return err;
}
