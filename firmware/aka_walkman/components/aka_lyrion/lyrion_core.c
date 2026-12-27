// What the server's messages, the player's keys and the connection do. Plain C,
// tested on the host.
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lyrion_core_priv.h"

#define SKIP_MAX_MS 30000
#define TIMED_PAUSE_MAX_MS 10000
#define IR_SPACING_MS 1000 // further apart than a held key's repeats
#define DEFAULT_NAME "aka_walkman"
#define CAPABILITIES                                                              \
    "Model=squeezelite,ModelName=aka_walkman,AccuratePlayPoints=0,HasDigitalOut=0," \
    "HasPolarityInversion=0,Balance=0,Firmware=aka,MaxSampleRate=192000,"           \
    "flc,mp3,aac,ogg,ops,pcm,aif,wav"

void lyrion_core_init(lyrion_core_t *core, const uint8_t mac[LYRION_MAC_BYTES])
{
    *core = (lyrion_core_t){0};
    memcpy(core->mac, mac, LYRION_MAC_BYTES);
    snprintf(core->name, sizeof(core->name), "%s", DEFAULT_NAME);
}

// Cuts off what plays and forgets the track. The session stays ours.
static void drop(lyrion_core_t *core, bool flush)
{
    if (core->loaded) {
        lyrion_port_decode_stop(flush);
        lyrion_stream_t stream;
        lyrion_port_stream_status(&stream);
        core->received += stream.bytes;
        lyrion_port_stream_close();
    }
    core->loaded = false;
    core->decoding = false;
    core->heard = false;
    core->paused = false;
    core->resume_at_ms = 0;
    core->info = (aka_session_info_t){.title = LYRION_IDLE_TITLE, .state = AKA_SESSION_STOPPED};
}

void lyrion_core_connected(lyrion_core_t *core)
{
    drop(core, true);
    core->connected = true;
    core->redirect_ip4 = 0;
    core->volume =
        lyrion_volume_connect(core->volume, lyrion_port_volume(), lyrion_port_now_ms());
    lyrion_decode_t decode;
    lyrion_port_decode_status(&decode);
    core->underruns_at_start = decode.underruns;
    core->stats_ms = lyrion_port_now_ms();

    lyrion_hello_t hello = {.reconnect = core->was_connected,
                            .bytes_received = core->received,
                            .capabilities = CAPABILITIES};
    memcpy(hello.mac, core->mac, sizeof(hello.mac));
    uint8_t packet[LYRION_PACKET_MAX];
    lyrion_port_send(packet, lyrion_proto_helo(packet, sizeof(packet), &hello));
    core->was_connected = true;
    lyrion_report_publish(core);
}

void lyrion_core_lost(lyrion_core_t *core)
{
    drop(core, true);
    core->connected = false;
    core->volume = lyrion_volume_hold(core->volume);
    lyrion_report_publish(core);
}

static void start_stream(lyrion_core_t *core, const lyrion_start_t *start)
{
    lyrion_decode_t decode;
    lyrion_port_decode_status(&decode);
    // The next track of a playlist arrives when the decoder is through with this
    // one, and follows it into the output. Anything else starts afresh.
    const bool follows = core->loaded && core->decoding && decode.serial == core->serial
                         && decode.done;
    lyrion_report_stat(core, "STMf", 0);
    if (!follows) {
        drop(core, true);
        lyrion_port_take_output();
    } else {
        lyrion_stream_t stream;
        lyrion_port_stream_status(&stream);
        core->received += stream.bytes;
    }
    core->serial++;
    core->loaded = true;
    core->format = start->format;
    core->autostart = start->autostart;
    core->threshold = start->threshold;
    core->answered = false;
    core->buffered = false;
    core->decoding = false;
    core->told_done = false;
    core->told_ran_dry = false;
    core->told_failed = false;
    core->told_closed = false;
    core->released = false;
    lyrion_port_stream_open(start->ip4, start->port, start->request, start->request_len,
                            start->autostart >= 2);
    lyrion_report_stat(core, "STMc", 0);
}

static void pause_output(lyrion_core_t *core, bool on)
{
    core->paused = on;
    lyrion_port_decode_pause(on);
    lyrion_report_publish(core);
}

static void unpause(lyrion_core_t *core, uint32_t at_ms)
{
    if (!core->loaded) {
        // Nothing to go on with: the server is told the track is over.
        lyrion_report_stat(core, "STMu", 0);
        return;
    }
    core->released = true;
    const uint32_t now = lyrion_port_now_ms();
    const bool later = at_ms != 0 && at_ms - now < TIMED_PAUSE_MAX_MS;
    core->resume_at_ms = later ? at_ms : 0;
    // With a time to come the output is held until then, also for a track that
    // has not started: a group of players starts together.
    pause_output(core, later);
    lyrion_report_stat(core, "STMr", 0);
}

static void pause_for(lyrion_core_t *core, uint32_t ms)
{
    pause_output(core, true);
    if (ms == 0) {
        core->resume_at_ms = 0;
        lyrion_report_stat(core, "STMp", 0);
    } else {
        // A nudge to stay in step with other players: carries on by itself.
        const uint32_t wait = ms < TIMED_PAUSE_MAX_MS ? ms : TIMED_PAUSE_MAX_MS;
        core->resume_at_ms = lyrion_port_now_ms() + wait;
    }
}

static void set_name(lyrion_core_t *core, const lyrion_msg_t *msg)
{
    if (!msg->setd_query) {
        const size_t text = strnlen(msg->setd_data, msg->setd_len);
        const size_t n = text < sizeof(core->name) - 1 ? text : sizeof(core->name) - 1;
        memcpy(core->name, msg->setd_data, n);
        core->name[n] = '\0';
    }
    uint8_t packet[LYRION_PACKET_MAX];
    lyrion_port_send(packet, lyrion_proto_setd_name(packet, sizeof(packet), core->name));
}

static void server_volume(lyrion_core_t *core, const lyrion_msg_t *msg)
{
    // Without `adjust` the server leaves the volume to the player.
    if (!msg->gain_adjust) {
        return;
    }
    const int wanted = lyrion_proto_gain_volume(msg->gain_left, msg->gain_right);
    core->volume = lyrion_volume_server(core->volume, wanted, lyrion_port_now_ms());
}

static void handle(lyrion_core_t *core, const lyrion_msg_t *msg)
{
    switch (msg->type) {
    case LYRION_MSG_STRM_START: start_stream(core, &msg->start); break;
    case LYRION_MSG_STRM_PAUSE: pause_for(core, msg->value); break;
    case LYRION_MSG_STRM_UNPAUSE: unpause(core, msg->value); break;
    case LYRION_MSG_STRM_STOP:
    case LYRION_MSG_STRM_FLUSH:
        drop(core, true);
        lyrion_report_stat(core, "STMf", 0);
        lyrion_report_publish(core);
        break;
    case LYRION_MSG_STRM_STATUS: lyrion_report_stat(core, "STMt", msg->value); break;
    case LYRION_MSG_STRM_SKIP:
        lyrion_port_decode_skip(msg->value < SKIP_MAX_MS ? msg->value : SKIP_MAX_MS);
        break;
    case LYRION_MSG_CONT:
        if (core->autostart >= 2) {
            core->autostart -= 2;
            lyrion_port_stream_continue(msg->value);
        }
        break;
    case LYRION_MSG_CODC: core->format = msg->codec; break;
    case LYRION_MSG_AUDG: server_volume(core, msg); break;
    case LYRION_MSG_SETD:
        if (msg->setd_id == 0) {
            set_name(core, msg);
        }
        break;
    case LYRION_MSG_SERV: core->redirect_ip4 = msg->value; break;
    case LYRION_MSG_MALFORMED:
        ESP_LOGW(LYRION_TAG, "bad message op=%.4s", msg->opcode);
        break;
    case LYRION_MSG_AUDE: // the DAC is muted by stopping
    default: break;
    }
}

void lyrion_core_message(lyrion_core_t *core, const uint8_t *frame, size_t len)
{
    lyrion_msg_t msg;
    lyrion_proto_parse(frame, len, &msg);
    handle(core, &msg);
    lyrion_core_tick(core);
}

static void send_remote(lyrion_core_t *core, uint32_t code)
{
    const uint32_t now = lyrion_port_now_ms();
    const uint32_t earliest = core->ir_ms + IR_SPACING_MS;
    core->ir_ms = (int32_t)(now - earliest) > 0 ? now : earliest;
    uint8_t packet[LYRION_PACKET_MAX];
    lyrion_port_send(packet, lyrion_proto_ir(packet, sizeof(packet), core->ir_ms, code));
}

// The player's volume has been changed already; the server only hears which way.
static void volume_key(lyrion_core_t *core, int direction)
{
    core->volume = lyrion_volume_user(core->volume, lyrion_port_volume(), lyrion_port_now_ms());
    if (core->connected && direction != 0) {
        send_remote(core, direction > 0 ? LYRION_IR_VOLUME_UP : LYRION_IR_VOLUME_DOWN);
    }
}

void lyrion_core_key(lyrion_core_t *core, lyrion_key_t key, int value)
{
    if (key == LYRION_KEY_VOLUME) {
        volume_key(core, value);
        return;
    }
    if (!core->connected) {
        return;
    }
    const bool playing = core->loaded && !core->paused;
    if (key == LYRION_KEY_PLAY_PAUSE) {
        if (!core->loaded) {
            lyrion_port_take_output();
        }
        send_remote(core, playing ? LYRION_IR_PAUSE : LYRION_IR_PLAY);
    } else {
        send_remote(core, key == LYRION_KEY_NEXT ? LYRION_IR_NEXT : LYRION_IR_PREV);
    }
}

void lyrion_core_yield(lyrion_core_t *core)
{
    if (!core->loaded) {
        return;
    }
    // Held until a time the server gave counts as playing: it goes on by itself.
    const bool held = core->resume_at_ms != 0;
    const bool playing = (!core->paused || held) && !core->told_ran_dry;
    drop(core, false);
    if (core->connected) {
        if (playing) {
            send_remote(core, LYRION_IR_PAUSE);
        }
        lyrion_report_stat(core, "STMf", 0);
    }
    lyrion_report_publish(core);
}

void lyrion_core_leave(lyrion_core_t *core)
{
    drop(core, true);
    core->connected = false;
    const int back = lyrion_volume_leave(core->volume, lyrion_port_volume());
    if (back != LYRION_VOLUME_NONE) {
        lyrion_port_set_volume(back);
    }
}
