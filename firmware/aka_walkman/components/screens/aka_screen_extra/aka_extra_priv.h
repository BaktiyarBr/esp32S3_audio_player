// Parts of aka_screen_extra that only this component and its tests use.
// Everything but aka_extra_port.c is plain C, tested on the host; it reaches the
// rest of the firmware only through the aka_extra_port_* functions, aka_ui and
// aka_console.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_events.h"
#include "aka_extra_meter.h"
#include "aka_lcd.h"
#include "aka_screen_extra.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define AKA_EXTRA_SPLASH_MS 1100       // at least 1 s on the screen
#define AKA_EXTRA_LOCK_MS 1200         // still there when read 1 s after the key
#define AKA_EXTRA_METER_PERIOD_MS 66   // 15 pictures a second
#define AKA_EXTRA_ANIMATION_MS 100     // the other screens that change by time
#define AKA_EXTRA_FRAME_MS 66          // of the splash, which moves
#define AKA_EXTRA_CLOSE_RETRY_MS 500   // a close or open not done is asked again
#define AKA_EXTRA_ERROR_SETTLE_MS 100  // an asked for error screen is up by then
#define AKA_EXTRA_PROGRESS_BYTES 64    // of the progress text, with terminator
#define AKA_EXTRA_CODE_BYTES 11        // of an error code, with terminator

// Which of the screens is the visible one.
typedef enum {
    AKA_EXTRA_SPLASH,
    AKA_EXTRA_SPECTRUM,
    AKA_EXTRA_VU,
    AKA_EXTRA_CHARGING,
    AKA_EXTRA_PROGRESS,
    AKA_EXTRA_ERROR,
    AKA_EXTRA_LOCKED,
    AKA_EXTRA_WARNING, // critical battery
    AKA_EXTRA_SCREEN_COUNT,
} aka_extra_screen_t;

// What the source picker offers, in the order of its rows. aka_mode cannot be
// asked which modes there are, so a new network client gets a row here.
typedef enum {
    AKA_EXTRA_SOURCE_LOCAL,
    AKA_EXTRA_SOURCE_AIRPLAY,
    AKA_EXTRA_SOURCE_USB,
    AKA_EXTRA_SOURCE_LYRION,
    AKA_EXTRA_SOURCE_SNAPCAST,
    AKA_EXTRA_SOURCE_SPOTIFY,
    AKA_EXTRA_SOURCE_COUNT,
} aka_extra_source_t;

// State (aka_extra_state.c): what events, the console and the API tell the
// screens. Every function may be called from any task.

// As after boot; for the host tests.
void aka_extra_state_reset(void);
// A screen says that it became the visible one, or stopped being it.
void aka_extra_shown(aka_extra_screen_t screen, bool visible);
bool aka_extra_visible(aka_extra_screen_t screen);
// Closes the visible screen `screen`. The UI takes it later, so asking again
// meanwhile does nothing: a second pop would close the screen underneath. An
// event asks before the UI draws, and then its pop comes before anything else
// that the same event opens.
void aka_extra_close(aka_extra_screen_t screen);
// The error screen is up: the progress reports made before that error are out
// of date.
void aka_extra_error_on_screen(void);
bool aka_extra_progress_over(void);
// The last error was reported long enough ago for its screen to be up. Before
// that, a progress screen must not close: its pop could take the error.
bool aka_extra_error_settled(void);
// How often the animation task has work: a new picture for the visible screen,
// or new levels for whoever listens; 0: none.
uint32_t aka_extra_tick_period_ms(void);
// Whether that work includes a new picture.
bool aka_extra_tick_draws(void);
// One event of the firmware; `data` is its payload (aka_events.h).
void aka_extra_event(aka_event_id_t id, const void *data);
// `ui event <name>`: acts as the event would, without telling anyone else.
// false for an unknown name.
bool aka_extra_inject(const char *name);
// Charging and nothing playing: the charging screen has a reason to be there.
bool aka_extra_charging_idle(void);
// Charging started after the critical battery warning came up.
bool aka_extra_warning_over(void);
int aka_extra_progress_now(char text[AKA_EXTRA_PROGRESS_BYTES]);
void aka_extra_error_now(char code[AKA_EXTRA_CODE_BYTES]);
// The cause of the error went away (the card is back).
bool aka_extra_error_cleared(void);
// The buttons are locked and the last refused key is still fresh.
bool aka_extra_lock_notice_due(void);

// Who listens to the sound (aka_extra_bands.c, with aka_bands.h), UI task only.

// The visualizer became visible, or stopped being it.
void aka_extra_meter_seen(bool seen);
// Whether anybody does; any task.
bool aka_extra_listening(void);
// Forgets who does, without telling the port; for the host tests.
void aka_extra_bands_reset(void);

// ---------------- what runs (aka_extra_progress.c), UI task only ----------------

// The charge or the update, `percent` done; `since_ms`: when the screen came up.
void aka_extra_progress_draw(const char *title, const char *hint, int percent, uint32_t since_ms);

// Keys shared by the screens (aka_extra_keys.c).

// Closes the message screen `screen` on the knob push that the framework calls
// "select".
bool aka_extra_close_on_select(const aka_event_key_t *key, aka_extra_screen_t screen);

// Boot splash (aka_extra_splash.c): replaces the first screen with the splash.
void aka_extra_splash_start(void);
// Leaves the splash, if it is up, before its time is over.
void aka_extra_splash_end(void);

// Console (aka_extra_console.c): aka_ui's `ui` command is there to hand on to.
bool aka_extra_console_chained(void);

// Hardware and RTOS (aka_extra_port.c, faked by the host tests)
uint32_t aka_extra_port_now_ms(void);
void aka_extra_port_lock(void);
void aka_extra_port_unlock(void);
void aka_extra_port_wake(void); // what is visible has changed
const char *aka_extra_port_version(void);
bool aka_extra_port_idle(void); // nothing is loaded in the active session
bool aka_extra_port_sd_mounted(void);
int aka_extra_port_battery_percent(void); // or AKA_SOC_UNKNOWN
int aka_extra_port_minutes_to_full(void); // of the charging battery; -1: not known
const char *aka_extra_port_mode(void);    // the mode manager's name of what is on
unsigned aka_extra_port_sources(void);    // bit n: source n is built in
void aka_extra_port_post_source(const char *mode);
void aka_extra_port_meter(bool on); // listen to the audio, or stop
aka_extra_levels_t aka_extra_port_levels(void);
