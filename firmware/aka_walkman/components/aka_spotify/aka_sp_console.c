// The console command "spotify". It never prints the login or the key.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_sp_rtos.h"
#include "aka_sp_store.h"
#include "aka_sp_text.h"

static const char *login_text(aka_sp_state_t state)
{
    switch (state) {
    case AKA_SP_CONNECTING: return "connecting";
    case AKA_SP_ONLINE: return "online";
    default: return "logged out";
    }
}

static void print_status(void)
{
    aka_sp_state_t state = AKA_SP_LOGGED_OUT;
    const bool on = aka_sp_mode_state(&state);
    aka_sp_creds_t creds;
    const bool kept = aka_sp_store_load(&creds);
    char id[65] = "";
    char secret[65] = "";
    const bool app = aka_sp_store_app_key(id, sizeof(id), secret, sizeof(secret));
    printf("spotify: mode=%s login=%s stored_login=%s app_key=%s\n", on ? "on" : "off",
           login_text(state), aka_sp_hidden(kept ? creds.user : ""),
           aka_sp_hidden(app ? secret : ""));
    memset(&creds, 0, sizeof(creds));
    memset(secret, 0, sizeof(secret));
}

static esp_err_t cmd_spotify(int argc, char **argv)
{
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "status") == 0)) {
        print_status();
        return ESP_OK;
    }
    if (argc == 2 && strcmp(argv[1], "forget") == 0) {
        aka_sp_mode_forget();
        return ESP_OK;
    }
    return aka_console_fail("usage: spotify [status|forget]");
}

AKA_CONSOLE_CMD(spotify, "Spotify Connect: status, forget the stored login", cmd_spotify);
