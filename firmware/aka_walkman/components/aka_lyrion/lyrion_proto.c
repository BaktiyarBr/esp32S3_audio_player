// SlimProto frames in and out. Plain C, tested on the host.
#include "lyrion_proto.h"

#include <math.h>
#include <string.h>

#include "aka_dsp.h"

#define OPCODE_BYTES 4
#define PACKET_HEAD 8 // opcode and length

#define STRM_BYTES 28
#define AUDG_BYTES 22
#define CONT_BYTES 8
#define CODC_BYTES 9
#define AUDE_BYTES 6
#define SETD_BYTES 5
#define SERV_BYTES 8

#define HELO_BYTES 36 // of the payload, without the capabilities
#define STAT_BYTES 53
#define IR_BYTES 10
#define DEVICE_SQUEEZEPLAY 12
#define RECONNECT_FLAGS 0x4000
#define NO_SIGNAL 0xffff
#define GAIN_UNITY 65536.0f
#define GAIN_SLACK_DB 0.05f // rounding of the server's fixed point

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)get16(p) << 16) | get16(p + 2);
}

static uint8_t *put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
    return p + 2;
}

static uint8_t *put32(uint8_t *p, uint32_t value)
{
    return put16(put16(p, (uint16_t)(value >> 16)), (uint16_t)value);
}

// Frame offsets count from the opcode.
static lyrion_msg_type_t parse_strm(const uint8_t *frame, size_t len, lyrion_msg_t *out)
{
    if (len < STRM_BYTES) {
        return LYRION_MSG_MALFORMED;
    }
    out->value = get32(frame + 18);
    switch (frame[4]) {
    case 'p': return LYRION_MSG_STRM_PAUSE;
    case 'u': return LYRION_MSG_STRM_UNPAUSE;
    case 'q': return LYRION_MSG_STRM_STOP;
    case 'f': return LYRION_MSG_STRM_FLUSH;
    case 'a': return LYRION_MSG_STRM_SKIP;
    case 't':
        // The stamp goes back in the bytes it came in.
        memcpy(&out->value, frame + 18, sizeof(out->value));
        return LYRION_MSG_STRM_STATUS;
    case 's': break;
    default: return LYRION_MSG_UNKNOWN;
    }
    lyrion_start_t *start = &out->start;
    start->autostart = (uint8_t)(frame[5] - '0');
    start->format = (lyrion_format_t){.format = (char)frame[6],
                                      .pcm_size = (char)frame[7],
                                      .pcm_rate = (char)frame[8],
                                      .pcm_channels = (char)frame[9],
                                      .pcm_endian = (char)frame[10]};
    start->threshold = (uint32_t)frame[11] * 1024;
    start->output_threshold_ms = (uint32_t)frame[16] * 100;
    start->port = get16(frame + 22);
    memcpy(&start->ip4, frame + 24, sizeof(start->ip4));
    start->request = (const char *)frame + STRM_BYTES;
    start->request_len = len - STRM_BYTES;
    if (start->autostart > 3 || start->request_len > LYRION_HEADER_MAX) {
        return LYRION_MSG_MALFORMED;
    }
    return LYRION_MSG_STRM_START;
}

static lyrion_msg_type_t parse_other(const uint8_t *frame, size_t len, lyrion_msg_t *out)
{
    if (memcmp(frame, "audg", OPCODE_BYTES) == 0) {
        if (len < AUDG_BYTES) {
            return LYRION_MSG_MALFORMED;
        }
        out->gain_adjust = frame[12] != 0;
        out->gain_left = get32(frame + 14);
        out->gain_right = get32(frame + 18);
        return LYRION_MSG_AUDG;
    }
    if (memcmp(frame, "cont", OPCODE_BYTES) == 0) {
        if (len < CONT_BYTES) {
            return LYRION_MSG_MALFORMED;
        }
        out->value = get32(frame + 4);
        return LYRION_MSG_CONT;
    }
    if (memcmp(frame, "codc", OPCODE_BYTES) == 0) {
        if (len < CODC_BYTES) {
            return LYRION_MSG_MALFORMED;
        }
        out->codec = (lyrion_format_t){.format = (char)frame[4],
                                       .pcm_size = (char)frame[5],
                                       .pcm_rate = (char)frame[6],
                                       .pcm_channels = (char)frame[7],
                                       .pcm_endian = (char)frame[8]};
        return LYRION_MSG_CODC;
    }
    if (memcmp(frame, "aude", OPCODE_BYTES) == 0) {
        return len < AUDE_BYTES ? LYRION_MSG_MALFORMED : LYRION_MSG_AUDE;
    }
    if (memcmp(frame, "setd", OPCODE_BYTES) == 0) {
        if (len < SETD_BYTES) {
            return LYRION_MSG_MALFORMED;
        }
        out->setd_id = frame[4];
        out->setd_query = len == SETD_BYTES;
        out->setd_data = (const char *)frame + SETD_BYTES;
        out->setd_len = len - SETD_BYTES;
        return LYRION_MSG_SETD;
    }
    if (memcmp(frame, "serv", OPCODE_BYTES) == 0) {
        if (len < SERV_BYTES) {
            return LYRION_MSG_MALFORMED;
        }
        memcpy(&out->value, frame + 4, sizeof(out->value)); // an address
        return LYRION_MSG_SERV;
    }
    return LYRION_MSG_UNKNOWN;
}

void lyrion_proto_parse(const uint8_t *frame, size_t len, lyrion_msg_t *out)
{
    *out = (lyrion_msg_t){.type = LYRION_MSG_MALFORMED};
    if (len < OPCODE_BYTES) {
        return;
    }
    memcpy(out->opcode, frame, OPCODE_BYTES);
    out->type = memcmp(frame, "strm", OPCODE_BYTES) == 0 ? parse_strm(frame, len, out)
                                                         : parse_other(frame, len, out);
}

// The opcode and length of a packet, and where its payload starts.
static uint8_t *head(uint8_t *out, const char *opcode, size_t payload)
{
    memcpy(out, opcode, OPCODE_BYTES);
    return put32(out + OPCODE_BYTES, (uint32_t)payload);
}

size_t lyrion_proto_helo(uint8_t *out, size_t size, const lyrion_hello_t *hello)
{
    const size_t capabilities = strlen(hello->capabilities);
    const size_t payload = HELO_BYTES + capabilities;
    if (size < PACKET_HEAD + payload) {
        return 0;
    }
    uint8_t *p = head(out, "HELO", payload);
    *p++ = DEVICE_SQUEEZEPLAY;
    *p++ = 0; // revision
    memcpy(p, hello->mac, LYRION_MAC_BYTES);
    p += LYRION_MAC_BYTES;
    memset(p, 0, 16); // uuid: none
    p = put16(p + 16, hello->reconnect ? RECONNECT_FLAGS : 0);
    p = put32(p, (uint32_t)(hello->bytes_received >> 32));
    p = put32(p, (uint32_t)hello->bytes_received);
    *p++ = 'e';
    *p++ = 'n';
    memcpy(p, hello->capabilities, capabilities);
    return PACKET_HEAD + payload;
}

size_t lyrion_proto_stat(uint8_t *out, size_t size, const lyrion_stat_t *stat)
{
    if (size < PACKET_HEAD + STAT_BYTES) {
        return 0;
    }
    uint8_t *p = head(out, "STAT", STAT_BYTES);
    memcpy(p, stat->event, OPCODE_BYTES);
    p += OPCODE_BYTES;
    memset(p, 0, 3); // num_crlf, mas_initialized, mas_mode
    p = put32(p + 3, stat->stream_size);
    p = put32(p, stat->stream_fill);
    p = put32(p, (uint32_t)(stat->bytes_received >> 32));
    p = put32(p, (uint32_t)stat->bytes_received);
    p = put16(p, NO_SIGNAL);
    p = put32(p, stat->jiffies);
    p = put32(p, stat->output_size);
    p = put32(p, stat->output_fill);
    p = put32(p, stat->elapsed_ms / 1000);
    p = put16(p, 0); // voltage
    p = put32(p, stat->elapsed_ms);
    memcpy(p, &stat->server_stamp, sizeof(stat->server_stamp));
    put16(p + sizeof(stat->server_stamp), 0); // error code
    return PACKET_HEAD + STAT_BYTES;
}

size_t lyrion_proto_dsco(uint8_t *out, size_t size, uint8_t reason)
{
    if (size < PACKET_HEAD + 1) {
        return 0;
    }
    *head(out, "DSCO", 1) = reason;
    return PACKET_HEAD + 1;
}

size_t lyrion_proto_resp_header(uint8_t *out, size_t size, size_t payload_len)
{
    if (size < PACKET_HEAD) {
        return 0;
    }
    head(out, "RESP", payload_len);
    return PACKET_HEAD;
}

size_t lyrion_proto_setd_name(uint8_t *out, size_t size, const char *name)
{
    const size_t text = strlen(name) + 1;
    if (size < PACKET_HEAD + 1 + text) {
        return 0;
    }
    uint8_t *p = head(out, "SETD", 1 + text);
    *p++ = 0; // id 0: the name
    memcpy(p, name, text);
    return PACKET_HEAD + 1 + text;
}

size_t lyrion_proto_ir(uint8_t *out, size_t size, uint32_t jiffies, uint32_t code)
{
    if (size < PACKET_HEAD + IR_BYTES) {
        return 0;
    }
    uint8_t *p = put32(head(out, "IR  ", IR_BYTES), jiffies);
    *p++ = 0; // format
    *p++ = 0; // bits
    put32(p, code);
    return PACKET_HEAD + IR_BYTES;
}

uint32_t lyrion_proto_pcm_rate(char code)
{
    static const uint32_t RATES[] = {11025, 22050, 32000,  44100,  48000,
                                     8000,  12000, 16000,  24000,  96000,
                                     88200, 176400, 192000, 352800, 384000};
    const int index = code - '0';
    return index >= 0 && index < (int)(sizeof(RATES) / sizeof(RATES[0])) ? RATES[index] : 0;
}

int lyrion_proto_gain_volume(uint32_t gain_left, uint32_t gain_right)
{
    // One volume for both channels: the quieter one, so that a balance setting
    // never makes either side louder than the server asked.
    const uint32_t gain = gain_left < gain_right ? gain_left : gain_right;
    if (gain == 0) {
        return 0;
    }
    const float wanted_db = 20.0f * log10f((float)gain / GAIN_UNITY) + GAIN_SLACK_DB;
    int volume = 0;
    while (volume < AKA_DSP_VOLUME_MAX && aka_dsp_volume_db(volume + 1) <= wanted_db) {
        volume++;
    }
    return volume;
}
