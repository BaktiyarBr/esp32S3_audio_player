#include "aka_snap_volume.h"

void aka_snap_volume_init(aka_snap_volume_t *volume, int player)
{
    *volume = (aka_snap_volume_t){.own = player, .player = player, .server = -1, .target = -1};
}

void aka_snap_volume_connected(aka_snap_volume_t *volume)
{
    volume->server = -1;
    volume->target = -1;
    volume->report = false;
}

void aka_snap_volume_server(aka_snap_volume_t *volume, int server)
{
    if (server == volume->server) {
        return; // settings sent for something else
    }
    const bool first = volume->server < 0;
    volume->server = server;
    if (first && server > volume->player) {
        volume->target = -1;
        volume->report = true;
        return;
    }
    volume->target = server == volume->player ? -1 : server;
}

// The user changed it on the player.
static void chosen(aka_snap_volume_t *volume, int player)
{
    volume->own = player;
    volume->player = player;
    volume->target = -1;
    volume->report = true;
}

int aka_snap_volume_tick(aka_snap_volume_t *volume, int player, bool audible)
{
    if (player != volume->player) {
        chosen(volume, player);
        return -1;
    }
    if (volume->target < 0 || !audible) {
        return -1;
    }
    return volume->target < player ? volume->target : player + 1;
}

void aka_snap_volume_set(aka_snap_volume_t *volume, int wanted, int player)
{
    volume->player = player;
    if (player != wanted) { // limited, or refused: the server hears the truth
        volume->target = -1;
        volume->report = true;
    } else if (player == volume->target) {
        volume->target = -1;
    }
}

bool aka_snap_volume_report(aka_snap_volume_t *volume, int *out)
{
    if (!volume->report) {
        return false;
    }
    volume->report = false;
    volume->server = volume->player;
    *out = volume->player;
    return true;
}

int aka_snap_volume_leave(const aka_snap_volume_t *volume, int player)
{
    return player == volume->player && player > volume->own ? volume->own : -1;
}
