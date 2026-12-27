// The server: connecting and reconnecting, idle, status, and what the user
// asked for. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_mpd_core_priv.h"
#include "esp_log.h"

#define TAG AKA_MPD_TAG
#define NETWORK_WAIT_MS 500      // between looks for Wi-Fi
#define NETWORK_PATIENCE_MS 30000 // then the user is told
#define ARGUMENT_LINE_BYTES AKA_MPD_COMMAND_BYTES

aka_mpd_core_t *aka_mpd_core;

// Set by a browse that woke a dormant core: it must not take the screens from
// what is playing.
static bool quiet;
static uint32_t network_since;
static bool network_waiting;

static void free_slot(aka_mpd_cmd_t *slot, bool *taken)
{
    if (*taken) {
        aka_mpd_port_free(slot->data);
        slot->data = NULL;
        *taken = false;
    }
}

static void fail_browse(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (core->has_browse) {
        aka_mpd_port_page(core->browse.value, NULL);
        free_slot(&core->browse, &core->has_browse);
    }
}

bool aka_mpd_core_begin(void)
{
    aka_mpd_core = aka_mpd_port_alloc(sizeof(*aka_mpd_core));
    if (aka_mpd_core == NULL) {
        return false;
    }
    memset(aka_mpd_core, 0, sizeof(*aka_mpd_core));
    aka_mpd_core->status = (aka_mpd_status_t){.song_pos = -1, .song_id = -1, .volume = -1};
    aka_mpd_core->logged_song = -1;
    aka_mpd_core->next_try = aka_mpd_port_now_ms();
    quiet = false;
    network_waiting = false;
    aka_mpd_port_wifi(true);
    return true;
}

// Lets go of the sound, the session, the connection and Wi-Fi.
static void let_go(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    aka_mpd_audio_drop();
    core->listening = false;
    aka_mpd_conn_close(&core->conn);
    core->known = false;
    aka_mpd_port_session_end();
    core->announced = false;
    fail_browse();
    free_slot(&core->wish, &core->has_wish);
    aka_mpd_port_wifi(false);
}

void aka_mpd_yield(void)
{
    ESP_LOGI(TAG, "stopped: other source");
    // The player is not ours to stop.
    if (aka_mpd_core->audio == AKA_MPD_AUDIO_PLAYING) {
        aka_mpd_core->audio = AKA_MPD_AUDIO_BUFFERING;
    }
    let_go();
    aka_mpd_core->dormant = true;
    aka_mpd_publish();
}

void aka_mpd_core_end(void)
{
    if (aka_mpd_core == NULL) {
        return;
    }
    let_go();
    const aka_mpd_view_t nothing = {0};
    aka_mpd_port_view(&nothing);
    aka_mpd_port_free(aka_mpd_core);
    aka_mpd_core = NULL;
}

bool aka_mpd_core_awake(void)
{
    return aka_mpd_core != NULL && !aka_mpd_core->dormant;
}

static void link_lost(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    ESP_LOGW(TAG, "lost");
    core->known = false;
    core->tries = 1; // the next one is a reconnect
    core->next_try = aka_mpd_port_now_ms() + AKA_MPD_RETRY_MS;
}

// One command line; false after an ACK (reported) or a lost connection.
static bool run(const char *command, aka_mpd_pair_fn pair, void *ctx)
{
    switch (aka_mpd_conn_run(&aka_mpd_core->conn, command, pair, ctx)) {
    case AKA_MPD_OK:
        return true;
    case AKA_MPD_ACK:
        aka_mpd_report(aka_mpd_core->conn.error);
        return false;
    default:
        link_lost();
        return false;
    }
}

static void status_pair(void *ctx, const char *key, const char *value)
{
    aka_mpd_status_field(ctx, key, value);
}

static void song_pair(void *ctx, const char *key, const char *value)
{
    aka_mpd_song_field(ctx, key, value);
}

static const char *state_name(aka_mpd_state_t state)
{
    return state == AKA_MPD_PLAYING ? "play" : state == AKA_MPD_PAUSED ? "pause" : "stop";
}

// Asks how things stand. A change to playing, made by anyone while we were
// watching, is a request to hear it.
static void refresh(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    aka_mpd_status_t status = {.song_pos = -1, .song_id = -1, .volume = -1};
    if (!run("status\n", status_pair, &status)) {
        return;
    }
    aka_mpd_song_t *song = &core->song;
    *song = (aka_mpd_song_t){0};
    if (!run("currentsong\n", song_pair, song)) {
        return;
    }
    if (status.duration_ms == 0) {
        status.duration_ms = song->duration_ms;
    }
    const bool changed = !core->known || status.state != core->status.state;
    const bool started = core->known && changed && status.state == AKA_MPD_PLAYING;
    core->status = status;
    core->refreshed = aka_mpd_port_now_ms();
    core->known = true;
    if (changed) {
        ESP_LOGI(TAG, "state=%s", state_name(status.state));
    }
    if (status.song_id != core->logged_song) {
        core->logged_song = status.song_id;
        if (status.song_id >= 0) {
            ESP_LOGI(TAG, "song pos=%d title=%s", status.song_pos,
                     song->title[0] != '\0' ? song->title : aka_mpd_basename(song->file));
        }
    }
    // A connection that only serves the library screen leaves the sound alone.
    if (started && !quiet) {
        aka_mpd_audio_listen();
    }
}

// ---------------- what the user asked for ----------------

static bool run_number(const char *verb, unsigned value)
{
    char line[48];
    snprintf(line, sizeof(line), "%s %u\n", verb, value);
    return run(line, NULL, NULL);
}

static bool run_add(const char *uri)
{
    char line[ARGUMENT_LINE_BYTES];
    const char *args[] = {uri};
    if (!aka_mpd_command(line, sizeof(line), "add", args, 1, NULL)) {
        aka_mpd_report("name not usable");
        return false;
    }
    return run(line, NULL, NULL);
}

static bool play_album(const aka_mpd_query_t *query, unsigned index)
{
    char line[ARGUMENT_LINE_BYTES];
    if (!aka_mpd_findadd_command(query, line, sizeof(line))) {
        aka_mpd_report("name not usable");
        return false;
    }
    if (!run("clear\n", NULL, NULL) || !run(line, NULL, NULL)) {
        return false;
    }
    aka_mpd_audio_listen();
    return run_number("play", index);
}

// The player was paused by someone else while it played us.
static bool resume_held(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (!core->held) {
        return false;
    }
    core->held = false;
    aka_mpd_port_resume_player();
    return true;
}

static void play(void)
{
    const aka_mpd_state_t state = aka_mpd_core->status.state;
    aka_mpd_audio_listen();
    const bool resumed = resume_held();
    if (state == AKA_MPD_PAUSED) {
        (void)run("pause 0\n", NULL, NULL);
    } else if (state == AKA_MPD_STOPPED) {
        (void)run("play\n", NULL, NULL);
    } else if (!resumed) {
        ESP_LOGD(TAG, "already playing");
    }
}

// The play key: a silent player starts to sound, a sounding one pauses the
// server.
static void toggle(void)
{
    const aka_mpd_core_t *core = aka_mpd_core;
    const bool sounding = core->status.state == AKA_MPD_PLAYING && core->listening && !core->held;
    if (sounding) {
        (void)run("pause 1\n", NULL, NULL);
    } else {
        play();
    }
}

// A wish to hear something: it may take the screens and the player. The other
// wishes only change the server.
static bool claims_sound(aka_mpd_op_t op)
{
    switch (op) {
    case AKA_MPD_OP_PLAY:
    case AKA_MPD_OP_PLAY_POS:
    case AKA_MPD_OP_PLAY_ID:
    case AKA_MPD_OP_TOGGLE:
    case AKA_MPD_OP_NEXT:
    case AKA_MPD_OP_PREV:
    case AKA_MPD_OP_PLAY_URI:
    case AKA_MPD_OP_PLAY_ALBUM:
        return true;
    default:
        return false;
    }
}

// Choosing something else while the player is held: what is buffered is old,
// and the pause is over. The stream starts again.
static void release_held(aka_mpd_op_t op)
{
    const bool goes_on = op == AKA_MPD_OP_PLAY || op == AKA_MPD_OP_TOGGLE;
    if (aka_mpd_core->held && claims_sound(op) && !goes_on) {
        aka_mpd_audio_drop();
    }
}

static void execute(const aka_mpd_cmd_t *command)
{
    release_held(command->op);
    switch (command->op) {
    case AKA_MPD_OP_PLAY: play(); break;
    case AKA_MPD_OP_TOGGLE: toggle(); break;
    case AKA_MPD_OP_PLAY_POS:
        aka_mpd_audio_listen();
        (void)run_number("play", command->value);
        break;
    case AKA_MPD_OP_PLAY_ID:
        aka_mpd_audio_listen();
        (void)run_number("playid", command->value);
        break;
    case AKA_MPD_OP_PAUSE: (void)run("pause 1\n", NULL, NULL); break;
    case AKA_MPD_OP_STOP: (void)run("stop\n", NULL, NULL); break;
    case AKA_MPD_OP_NEXT:
        aka_mpd_audio_listen();
        (void)run("next\n", NULL, NULL);
        break;
    case AKA_MPD_OP_PREV:
        aka_mpd_audio_listen();
        (void)run("previous\n", NULL, NULL);
        break;
    case AKA_MPD_OP_SEEK: {
        char line[48];
        snprintf(line, sizeof(line), "seekcur %u.%03u\n", (unsigned)(command->value / 1000),
                 (unsigned)(command->value % 1000));
        (void)run(line, NULL, NULL);
        break;
    }
    case AKA_MPD_OP_CLEAR: (void)run("clear\n", NULL, NULL); break;
    case AKA_MPD_OP_ADD: (void)run_add(command->data); break;
    case AKA_MPD_OP_PLAY_URI:
        if (run("clear\n", NULL, NULL) && run_add(command->data)) {
            aka_mpd_audio_listen();
            (void)run("play\n", NULL, NULL);
        }
        break;
    case AKA_MPD_OP_PLAY_ALBUM: (void)play_album(command->data, command->value); break;
    default: break;
    }
    if (aka_mpd_core->conn.open) {
        refresh();
    }
}

static void browse(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    const uint32_t ticket = core->browse.value;
    if (ticket != aka_mpd_port_latest_ticket()) {
        free_slot(&core->browse, &core->has_browse); // nobody waits for it
        return;
    }
    const uint32_t since = aka_mpd_port_now_ms();
    aka_mpd_port_busy(true);
    const aka_mpd_result_t result = aka_mpd_list(&core->conn, core->browse.data, &core->page);
    aka_mpd_port_busy(false);
    if (result == AKA_MPD_OK) {
        ESP_LOGI(TAG, "list count=%u ms=%u", core->page.count,
                 (unsigned)(aka_mpd_port_now_ms() - since));
        aka_mpd_port_page(ticket, &core->page);
    } else {
        if (result == AKA_MPD_ACK) {
            aka_mpd_report(core->conn.error);
        } else {
            link_lost();
        }
        aka_mpd_port_page(ticket, NULL);
    }
    free_slot(&core->browse, &core->has_browse);
}

// Carries out what waits, or gives it up.
static void serve(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    const uint32_t now = aka_mpd_port_now_ms();
    if (core->conn.open && core->known && core->has_wish) {
        execute(&core->wish);
        free_slot(&core->wish, &core->has_wish);
    }
    if (core->conn.open && core->known && core->has_browse) {
        browse();
    }
    if (core->has_wish && now - core->wish.asked_ms >= AKA_MPD_PENDING_MS) {
        ESP_LOGE(TAG, "error not connected");
        free_slot(&core->wish, &core->has_wish);
    }
    if (core->has_browse && now - core->browse.asked_ms >= AKA_MPD_BROWSE_WAIT_MS) {
        ESP_LOGE(TAG, "error not connected");
        fail_browse();
    }
}

// ---------------- the connection ----------------

static void wake(bool for_browse)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (!core->dormant) {
        return;
    }
    core->dormant = false;
    core->toasted = false;
    core->tries = 0;
    core->next_try = aka_mpd_port_now_ms();
    network_waiting = false;
    quiet = for_browse;
    aka_mpd_port_wifi(true);
}

// Tells the user once per outage.
static void no_connection(const char *reason)
{
    if (!aka_mpd_core->toasted) {
        aka_mpd_core->toasted = true;
        aka_mpd_report(reason);
    } else {
        ESP_LOGW(TAG, "error %s", reason);
    }
}

static bool wait_for_network(void)
{
    if (aka_mpd_port_wifi_up()) {
        network_waiting = false;
        return false;
    }
    const uint32_t now = aka_mpd_port_now_ms();
    if (!network_waiting) {
        network_waiting = true;
        network_since = now;
    } else if (now - network_since >= NETWORK_PATIENCE_MS) {
        no_connection("no network");
        network_since = now;
    }
    aka_mpd_core->next_try = now + NETWORK_WAIT_MS;
    return true;
}

static void open_connection(const char *host, uint16_t port, const char *password)
{
    aka_mpd_core_t *core = aka_mpd_core;
    const uint32_t since = aka_mpd_port_now_ms();
    if (core->tries++ > 0) {
        ESP_LOGI(TAG, "reconnect");
    }
    core->next_try = since + AKA_MPD_RETRY_MS;
    const aka_mpd_result_t result = aka_mpd_conn_open(&core->conn, host, port, password);
    if (result == AKA_MPD_ACK) {
        no_connection(core->conn.error);
    } else if (result != AKA_MPD_OK) {
        no_connection("no connection");
    } else if (aka_mpd_conn_run(&core->conn, "status\n", NULL, NULL) != AKA_MPD_OK) {
        // Without a password that it wants, a server greets and refuses all.
        no_connection(core->conn.error[0] != '\0' ? core->conn.error : "no connection");
        aka_mpd_conn_close(&core->conn);
    } else {
        ESP_LOGI(TAG, "connected version=%s", core->conn.version);
        refresh();
        if (core->known) {
            core->tries = 0;
            core->toasted = false;
            core->announced = core->announced || !quiet;
        }
    }
}

static void try_connect(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    char server[AKA_MPD_SERVER_BYTES];
    char url[AKA_STREAM_URL_MAX];
    char password[AKA_MPD_PASSWORD_BYTES];
    aka_mpd_port_settings(server, url, password);
    char host[AKA_MPD_HOST_BYTES];
    uint16_t port = 0;
    if (server[0] == '\0' || !aka_mpd_address(server, host, &port)) {
        no_connection(server[0] == '\0' ? "set mpd_server" : "bad server address");
        core->next_try = aka_mpd_port_now_ms() + AKA_MPD_RETRY_MS;
        fail_browse();
    } else if (!wait_for_network()) {
        open_connection(host, port, password);
    }
    memset(password, 0, sizeof(password));
}

static void follow_server(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (!core->conn.open) {
        if ((int32_t)(aka_mpd_port_now_ms() - core->next_try) >= 0) {
            try_connect();
        }
        return;
    }
    if (aka_mpd_conn_changed(&core->conn)) {
        if (!core->conn.open) {
            link_lost();
            return;
        }
        refresh();
    } else if (aka_mpd_port_now_ms() - core->refreshed >= AKA_MPD_REFRESH_MS) {
        refresh();
    }
}

void aka_mpd_core_step(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (core == NULL || core->dormant || aka_mpd_audio_gave_way()) {
        return;
    }
    follow_server();
    serve();
    if (core->conn.open && aka_mpd_conn_idle(&core->conn) != AKA_MPD_OK) {
        link_lost();
    }
    aka_mpd_audio_step();
    aka_mpd_publish();
}

// ---------------- commands ----------------

static void keep(aka_mpd_cmd_t *slot, bool *taken, const aka_mpd_cmd_t *command)
{
    free_slot(slot, taken); // only the latest wish counts
    *slot = *command;
    *taken = true;
}

// Another server or password: the connection is made again, at once.
static void server_changed(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    aka_mpd_audio_drop();
    aka_mpd_conn_close(&core->conn);
    core->known = false;
    core->tries = 0;
    core->toasted = false;
    core->next_try = aka_mpd_port_now_ms();
}

// Another stream address: what plays starts again from it.
static void stream_changed(void)
{
    aka_mpd_audio_drop();
    aka_mpd_core->failures = 0;
}

// Another source started the player while it was not playing us.
static void player_started(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (core->audio == AKA_MPD_AUDIO_PLAYING) {
        core->held = false;
    } else if (!core->dormant && !quiet && aka_mpd_port_player_busy()) {
        aka_mpd_yield();
    }
}

void aka_mpd_core_command(const aka_mpd_cmd_t *command)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (core == NULL) {
        aka_mpd_port_free(command->data);
        return;
    }
    switch (command->op) {
    case AKA_MPD_OP_PLAYER_STARTED:
        player_started();
        break;
    case AKA_MPD_OP_PLAYER_PAUSED:
        core->held = core->audio == AKA_MPD_AUDIO_PLAYING;
        break;
    case AKA_MPD_OP_PLAYER_FAILED:
        core->errored = core->audio == AKA_MPD_AUDIO_PLAYING;
        break;
    case AKA_MPD_OP_QUIT:
        break;
    case AKA_MPD_OP_SERVER_CHANGED:
        server_changed();
        break;
    case AKA_MPD_OP_STREAM_CHANGED:
        stream_changed();
        break;
    case AKA_MPD_OP_WAKE:
        wake(true);
        break;
    case AKA_MPD_OP_BROWSE:
        wake(true);
        keep(&core->browse, &core->has_browse, command);
        serve();
        break;
    default: {
        const bool claims = claims_sound(command->op);
        wake(!claims);
        if (claims) {
            quiet = false;
            core->announced = true;
        }
        keep(&core->wish, &core->has_wish, command);
        serve();
        break;
    }
    }
}
