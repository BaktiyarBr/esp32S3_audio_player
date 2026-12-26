#include "aka_mp3_frame.h"

#include <string.h>

#define VERSION_MPEG25 0
#define VERSION_RESERVED 1
#define VERSION_MPEG1 3
#define LAYER_III 1 // as coded in the header
#define BITRATE_FREE 0
#define BITRATE_BAD 15
#define RATE_RESERVED 3
#define MODE_MONO 3

#define ID3V2_FOOTER_FLAG 0x10

#define XING_FRAMES_FLAG 0x1
#define XING_BYTES_FLAG 0x2
#define XING_TOC_FLAG 0x4
#define XING_QUALITY_FLAG 0x8
#define XING_TOC_BYTES 100
#define XING_ID_BYTES 4
#define CRC_BYTES 2
// From the start of the encoder name, which opens the LAME extension.
#define LAME_DELAY_OFFSET 21
#define LAME_DELAY_BYTES 3

static unsigned version_of(const uint8_t *bytes)
{
    return (bytes[1] >> 3) & 3;
}

bool aka_mp3_parse_header(const uint8_t bytes[AKA_MP3_HEADER_BYTES], aka_mp3_header_t *header)
{
    // kbit/s for MPEG-1, then MPEG-2 and 2.5.
    static const uint16_t bitrates[2][15] = {
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
    };
    static const uint32_t rates[3] = {44100, 48000, 32000};

    const unsigned version = version_of(bytes);
    const unsigned layer = (bytes[1] >> 1) & 3;
    const unsigned bitrate_index = bytes[2] >> 4;
    const unsigned rate_index = (bytes[2] >> 2) & 3;
    if (bytes[0] != 0xff || (bytes[1] & 0xe0) != 0xe0 || version == VERSION_RESERVED
        || layer != LAYER_III || bitrate_index == BITRATE_FREE || bitrate_index == BITRATE_BAD
        || rate_index == RATE_RESERVED) {
        return false;
    }
    const bool mpeg1 = version == VERSION_MPEG1;
    const unsigned halvings = mpeg1 ? 0 : (version == VERSION_MPEG25 ? 2 : 1);
    const uint32_t rate = rates[rate_index] >> halvings;
    const uint32_t samples = mpeg1 ? 1152 : 576;
    const uint32_t bits_per_second = bitrates[mpeg1 ? 0 : 1][bitrate_index] * 1000;
    const uint32_t padding = (bytes[2] >> 1) & 1;
    *header = (aka_mp3_header_t){
        .sample_rate = rate,
        .frame_bytes = (uint16_t)(samples / 8 * bits_per_second / rate + padding),
        .samples = (uint16_t)samples,
        .channels = (bytes[3] >> 6) == MODE_MONO ? 1 : 2,
    };
    return true;
}

bool aka_mp3_same_stream(const uint8_t *first, const uint8_t *second)
{
    // Byte 1 without the CRC bit, and the sample rate bits of byte 2.
    return ((first[1] ^ second[1]) & 0xfe) == 0 && ((first[2] ^ second[2]) & 0x0c) == 0;
}

bool aka_mp3_probe(const uint8_t *head, size_t len)
{
    if (len >= 3 && memcmp(head, "ID3", 3) == 0) {
        return true;
    }
    aka_mp3_header_t header;
    return len >= AKA_MP3_HEADER_BYTES && aka_mp3_parse_header(head, &header);
}

uint32_t aka_mp3_id3v2_bytes(const uint8_t bytes[AKA_MP3_ID3V2_HEADER_BYTES])
{
    if (memcmp(bytes, "ID3", 3) != 0 || bytes[3] == 0xff || bytes[4] == 0xff) {
        return 0;
    }
    uint32_t size = 0;
    for (int i = 6; i < AKA_MP3_ID3V2_HEADER_BYTES; i++) {
        if (bytes[i] & 0x80) { // the size has 7 bits a byte
            return 0;
        }
        size = (size << 7) | bytes[i];
    }
    const uint32_t footer = (bytes[5] & ID3V2_FOOTER_FLAG) ? AKA_MP3_ID3V2_HEADER_BYTES : 0;
    return AKA_MP3_ID3V2_HEADER_BYTES + size + footer;
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8
           | bytes[3];
}

// Where the tag starts in the first frame: right after the side information.
static size_t xing_offset(const uint8_t *frame)
{
    const bool mpeg1 = version_of(frame) == VERSION_MPEG1;
    const bool mono = (frame[3] >> 6) == MODE_MONO;
    const size_t side_info = mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17);
    const size_t crc = (frame[1] & 1) ? 0 : CRC_BYTES;
    return AKA_MP3_HEADER_BYTES + crc + side_info;
}

bool aka_mp3_parse_xing(const uint8_t *frame, size_t len, aka_mp3_xing_t *xing)
{
    *xing = (aka_mp3_xing_t){0};
    if (len < AKA_MP3_HEADER_BYTES) {
        return false;
    }
    size_t at = xing_offset(frame);
    if (at + XING_ID_BYTES + 4 > len
        || (memcmp(frame + at, "Xing", XING_ID_BYTES) != 0
            && memcmp(frame + at, "Info", XING_ID_BYTES) != 0)) {
        return false;
    }
    const uint32_t flags = be32(frame + at + XING_ID_BYTES);
    at += XING_ID_BYTES + 4;
    if ((flags & XING_FRAMES_FLAG) && at + 4 <= len) {
        xing->frames = be32(frame + at);
    }
    at += (flags & XING_FRAMES_FLAG) ? 4 : 0;
    at += (flags & XING_BYTES_FLAG) ? 4 : 0;
    at += (flags & XING_TOC_FLAG) ? XING_TOC_BYTES : 0;
    at += (flags & XING_QUALITY_FLAG) ? 4 : 0;
    if (at + LAME_DELAY_OFFSET + LAME_DELAY_BYTES <= len && frame[at] != 0) {
        const uint8_t *packed = frame + at + LAME_DELAY_OFFSET; // two 12-bit numbers
        xing->delay = (uint32_t)packed[0] << 4 | packed[1] >> 4;
        xing->padding = (uint32_t)(packed[1] & 0x0f) << 8 | packed[2];
    }
    return true;
}
