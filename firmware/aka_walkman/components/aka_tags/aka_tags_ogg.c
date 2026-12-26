// The comment header of Ogg Vorbis and Opus: the second packet of the stream,
// which may run over many pages. Plain C, tested on the host.
#include <string.h>

#include "aka_tags_priv.h"

#define PAGE_HEADER_BYTES 27
#define SEGMENT_FULL 255

typedef struct {
    aka_stream_t base;
    aka_file_t *file;
    uint64_t next_page;
    uint64_t data_pos;
    uint32_t serial;
    uint8_t segments[SEGMENT_FULL]; // their lengths, of the current page
    int count;
    int index;
    uint32_t left; // of the current segment
    bool last;     // the current segment ends the packet
} packet_t;

// Loads the next page of our stream. False at the end of the file or on damage.
static bool next_page(packet_t *packet)
{
    for (;;) {
        uint8_t header[PAGE_HEADER_BYTES];
        if (aka_file_read(packet->file, packet->next_page, header, sizeof(header))
                != sizeof(header)
            || memcmp(header, "OggS", 4) != 0) {
            return false;
        }
        const int count = header[26];
        uint8_t segments[SEGMENT_FULL];
        if (aka_file_read(packet->file, packet->next_page + sizeof(header), segments,
                          (size_t)count) != (size_t)count) {
            return false;
        }
        const uint64_t data = packet->next_page + sizeof(header) + (uint64_t)count;
        uint64_t size = 0;
        for (int i = 0; i < count; i++) {
            size += segments[i];
        }
        packet->next_page = data + size;
        const uint32_t serial = aka_le32(header + 14);
        const bool first = packet->count < 0;
        if (first) {
            packet->serial = serial;
        }
        if (serial == packet->serial && count > 0) {
            memcpy(packet->segments, segments, (size_t)count);
            packet->count = count;
            packet->index = 0;
            packet->data_pos = data;
            return true;
        }
    }
}

static size_t packet_read(aka_stream_t *stream, void *buffer, size_t len)
{
    packet_t *packet = (packet_t *)stream;
    size_t done = 0;
    while (done < len) {
        if (packet->left == 0) {
            if (packet->last || (packet->index >= packet->count && !next_page(packet))) {
                break;
            }
            packet->left = packet->segments[packet->index++];
            packet->last = packet->left < SEGMENT_FULL;
            continue;
        }
        size_t count = len - done < packet->left ? len - done : packet->left;
        if (buffer != NULL) {
            count = aka_file_read(packet->file, packet->data_pos, (uint8_t *)buffer + done, count);
        }
        if (count == 0) {
            break;
        }
        packet->data_pos += count;
        packet->left -= (uint32_t)count;
        done += count;
    }
    return done;
}

// Moves to the start of the next packet.
static void end_packet(packet_t *packet)
{
    while (packet_read(&packet->base, NULL, SIZE_MAX) > 0) {
    }
    packet->last = false;
}

void aka_ogg_parse(aka_file_t *file, aka_tags_t *tags)
{
    packet_t packet = {.base = {.read = packet_read}, .file = file, .count = -1};
    uint8_t magic[8];
    if (!aka_stream_exact(&packet.base, magic, sizeof(magic))) {
        tags->corrupt = true;
        return;
    }
    const bool vorbis = memcmp(magic, "\x01vorbis", 7) == 0;
    const bool opus = memcmp(magic, "OpusHead", 8) == 0;
    if (!vorbis && !opus) {
        return; // another codec in Ogg
    }
    end_packet(&packet);
    const size_t marker = vorbis ? 7 : 8;
    if (!aka_stream_exact(&packet.base, magic, marker)
        || memcmp(magic, vorbis ? "\x03vorbis" : "OpusTags", marker) != 0) {
        tags->corrupt = true;
        return;
    }
    aka_vorbis_comments_parse(&packet.base, tags);
}
