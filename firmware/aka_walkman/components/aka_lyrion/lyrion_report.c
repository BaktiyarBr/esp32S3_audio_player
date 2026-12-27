// What the server and the screens are told as the stream comes in, is decoded
// and is heard. Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lyrion_core_priv.h"

#define TIMER_MS 1000
#define STATS_MS 60000
#define OUTPUT_BYTES (4096 * 1024) // the audio engine's buffer, as told to the server
#define FRAME_BYTES 8
#define THRESHOLD_ROOM 4096

// Where a stream ends, in the server's words (squeezelite's disconnect codes).
#define CLOSED_OK 0
#define CLOSED_BY_PEER 2
#define UNREACHABLE 3

void lyrion_report_stat(lyrion_core_t *core, const char *event, uint32_t server_stamp)
{
    if (!core->connected) {
        return;
    }
    lyrion_stream_t stream;
    lyrion_decode_t decode;
    lyrion_port_stream_status(&stream);
    lyrion_port_decode_status(&decode);
    const uint64_t output = (uint64_t)decode.buffered_ms * decode.rate / 1000 * FRAME_BYTES;
    const lyrion_stat_t stat = {
        .event = event,
        .server_stamp = server_stamp,
        .stream_size = stream.size,
        .stream_fill = stream.fill,
        .bytes_received = stream.bytes,
        .output_size = OUTPUT_BYTES,
        .output_fill = output < OUTPUT_BYTES ? (uint32_t)output : OUTPUT_BYTES,
        .jiffies = lyrion_port_now_ms(),
        // Of the track heard: the next one may be on its way already.
        .elapsed_ms = core->heard && decode.heard_serial == core->heard_serial ? decode.elapsed_ms
                                                                                : 0,
    };
    uint8_t packet[LYRION_PACKET_MAX];
    lyrion_port_send(packet, lyrion_proto_stat(packet, sizeof(packet), &stat));
}

void lyrion_report_publish(lyrion_core_t *core)
{
    lyrion_decode_t decode;
    lyrion_port_decode_status(&decode);
    aka_session_info_t *info = &core->info;
    if (info->title[0] == '\0') {
        snprintf(info->title, sizeof(info->title), "%s", LYRION_IDLE_TITLE);
    }
    if (!core->connected) {
        snprintf(info->artist, sizeof(info->artist), "No server yet");
    }
    snprintf(info->source, sizeof(info->source), "%s", LYRION_SOURCE);
    info->state = !core->loaded || core->told_ran_dry ? AKA_SESSION_STOPPED
                  : core->paused                      ? AKA_SESSION_PAUSED
                                                      : AKA_SESSION_PLAYING;
    const bool heard = core->heard && decode.heard_serial == core->heard_serial;
    info->position_ms = heard ? decode.elapsed_ms : 0;
    lyrion_port_publish(info);
}

static const char *codec_name(char format)
{
    switch (format) {
    case 'f': return "FLAC";
    case 'm': return "MP3";
    case 'a': return "AAC";
    case 'o': return "Vorbis";
    case 'u': return "Opus";
    case 'p': return "PCM";
    default: return "Stream";
    }
}

static void describe(lyrion_core_t *core, const lyrion_decode_t *decode)
{
    lyrion_meta_t meta;
    const bool known = lyrion_port_meta(core->mac, &meta) && meta.title[0] != '\0';
    aka_session_info_t *info = &core->info;
    *info = (aka_session_info_t){0};
    snprintf(info->title, sizeof(info->title), "%s", known ? meta.title : LYRION_IDLE_TITLE);
    if (known) {
        snprintf(info->artist, sizeof(info->artist), "%s", meta.artist);
        snprintf(info->album, sizeof(info->album), "%s", meta.album);
    }
    info->duration_ms = known && meta.duration_ms > 0 ? meta.duration_ms : decode->duration_ms;
    const unsigned khz = (unsigned)(decode->rate / 1000);
    const unsigned tenth = (unsigned)(decode->rate % 1000 / 100);
    if (tenth != 0) {
        snprintf(info->format, sizeof(info->format), "%s %u/%u.%u",
                 codec_name(core->format.format), decode->bits, khz, tenth);
    } else {
        snprintf(info->format, sizeof(info->format), "%s %u/%u",
                 codec_name(core->format.format), decode->bits, khz);
    }
}

void lyrion_core_try_decode(lyrion_core_t *core)
{
    if (!core->loaded || core->decoding || core->told_failed || core->autostart >= 2
        || core->format.format == '?') {
        return;
    }
    lyrion_stream_t stream;
    lyrion_port_stream_status(&stream);
    const uint32_t most = stream.size > THRESHOLD_ROOM ? stream.size - THRESHOLD_ROOM : 0;
    const uint32_t wanted = core->threshold < most ? core->threshold : most;
    const bool enough = stream.done || stream.failed || stream.fill >= wanted;
    if (!stream.headers || !enough) {
        return;
    }
    if (core->autostart == 0 && !core->released) {
        if (!core->buffered) { // the server waits for this before it unpauses
            core->buffered = true;
            lyrion_report_stat(core, "STMl", 0);
        }
        return;
    }
    core->decoding = true;
    lyrion_port_decode_start(core->serial, &core->format);
    if (core->paused) {
        lyrion_port_decode_pause(true);
    }
}

static void send_response(lyrion_core_t *core, const lyrion_stream_t *stream)
{
    uint8_t head[16];
    lyrion_port_send(head, lyrion_proto_resp_header(head, sizeof(head), stream->header_len));
    lyrion_port_send(stream->header, stream->header_len);
    core->answered = true;
}

static void closed(lyrion_core_t *core, uint8_t reason)
{
    uint8_t packet[16];
    lyrion_port_send(packet, lyrion_proto_dsco(packet, sizeof(packet), reason));
    core->told_closed = true;
}

static void failed(lyrion_core_t *core, const char *shown)
{
    core->told_failed = true;
    snprintf(core->info.title, sizeof(core->info.title), "%s", shown);
    core->info.artist[0] = '\0';
    core->info.album[0] = '\0';
    lyrion_report_stat(core, "STMn", 0);
    lyrion_report_publish(core);
}

static void follow_stream(lyrion_core_t *core)
{
    lyrion_stream_t stream;
    lyrion_port_stream_status(&stream);
    if (stream.headers && !core->answered) {
        send_response(core, &stream);
    }
    if (!core->told_closed && (stream.done || stream.failed)) {
        closed(core, stream.done ? CLOSED_OK : stream.headers ? CLOSED_BY_PEER : UNREACHABLE);
    }
    if (stream.failed && !stream.headers && !core->told_failed) {
        ESP_LOGW(LYRION_TAG, "stream not reachable");
        failed(core, "Stream failed");
    }
}

static void follow_decoder(lyrion_core_t *core, const lyrion_decode_t *decode)
{
    if (!core->decoding || decode->serial != core->serial || core->told_failed) {
        return;
    }
    if (decode->error == LYRION_DECODE_NO_MEMORY) {
        ESP_LOGE(LYRION_TAG, "no memory for the stream");
        failed(core, "Not enough memory");
    } else if (decode->error == LYRION_DECODE_UNSUPPORTED) {
        ESP_LOGW(LYRION_TAG, "unsupported codec");
        failed(core, "Unsupported format");
    } else if (decode->done) {
        if (!core->told_done) { // the server sends the next track now
            core->told_done = true;
            lyrion_report_stat(core, "STMd", 0);
        }
    }
}

static void follow_output(lyrion_core_t *core, const lyrion_decode_t *decode)
{
    if (decode->heard_serial == core->serial && core->heard_serial != core->serial) {
        core->heard_serial = core->serial;
        core->heard = true;
        lyrion_report_stat(core, "STMs", 0);
        describe(core, decode);
        lyrion_report_publish(core);
    }
    const bool over = core->decoding && decode->serial == core->serial && decode->done
                      && decode->drained;
    if (over && core->heard && !core->told_ran_dry) {
        core->told_ran_dry = true;
        lyrion_report_stat(core, "STMu", 0);
        lyrion_report_publish(core);
    }
}

void lyrion_report_progress(lyrion_core_t *core)
{
    if (!core->loaded) {
        return;
    }
    follow_stream(core);
    lyrion_core_try_decode(core);
    lyrion_decode_t decode;
    lyrion_port_decode_status(&decode);
    follow_decoder(core, &decode); // "decoded" goes before "heard to the end"
    follow_output(core, &decode);
}

static void periodic(lyrion_core_t *core, uint32_t now)
{
    if (now - core->stat_ms >= TIMER_MS) {
        core->stat_ms = now;
        if (core->loaded && core->heard && !core->paused && !core->told_ran_dry) {
            lyrion_report_stat(core, "STMt", 0);
            lyrion_report_publish(core);
        }
    }
    if (core->connected && now - core->stats_ms >= STATS_MS) {
        core->stats_ms = now;
        lyrion_decode_t decode;
        lyrion_port_decode_status(&decode);
        ESP_LOGI(LYRION_TAG, "stats underruns=%" PRIu32,
                 decode.underruns - core->underruns_at_start);
    }
}

void lyrion_core_tick(lyrion_core_t *core)
{
    const uint32_t now = lyrion_port_now_ms();
    if (core->resume_at_ms != 0 && (int32_t)(now - core->resume_at_ms) >= 0) {
        core->resume_at_ms = 0;
        core->paused = false;
        lyrion_port_decode_pause(false);
    }
    lyrion_report_progress(core);
    periodic(core, now);
    int set = LYRION_VOLUME_NONE;
    core->volume = lyrion_volume_tick(core->volume, lyrion_port_volume(), now, &set);
    if (set != LYRION_VOLUME_NONE) {
        lyrion_port_set_volume(set);
        core->volume.expected = lyrion_port_volume(); // a limit may have cut it
    }
}
