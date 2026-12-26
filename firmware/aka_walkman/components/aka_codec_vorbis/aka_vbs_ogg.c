// Plain C, tested on the host.
#include <string.h>

#include "aka_vbs_ogg.h"
#include "aka_vbs_priv.h"

#define HEADER_BYTES 27
#define SEGMENTS_MAX 255
#define SEGMENT_FULL 255 // a packet goes on behind a segment of this size
#define PAGE_BYTES_MAX (HEADER_BYTES + SEGMENTS_MAX + SEGMENTS_MAX * SEGMENT_FULL)
#define ASSEMBLY_BYTES (128 * 1024) // far beyond any audio or setup packet
#define SCAN_BYTES 4096
// What a search may spend on "OggS" that starts no page. Damage has none or a
// few; a file made of them would be read and checksummed for minutes.
#define WASTE_BYTES_MAX (4 * 1024 * 1024)
#define MAGIC_BYTES 4
#define FLAG_CONTINUED 0x01
#define FLAG_EOS 0x04
#define CHECKSUM_AT 22
#define CHECKSUM_BYTES 4

// Ogg's checksum: polynomial 0x04c11db7, most significant bit first, from 0.
static const uint32_t crc_table[256] = {
    0x00000000, 0x04c11db7, 0x09823b6e, 0x0d4326d9, 0x130476dc, 0x17c56b6b,
    0x1a864db2, 0x1e475005, 0x2608edb8, 0x22c9f00f, 0x2f8ad6d6, 0x2b4bcb61,
    0x350c9b64, 0x31cd86d3, 0x3c8ea00a, 0x384fbdbd, 0x4c11db70, 0x48d0c6c7,
    0x4593e01e, 0x4152fda9, 0x5f15adac, 0x5bd4b01b, 0x569796c2, 0x52568b75,
    0x6a1936c8, 0x6ed82b7f, 0x639b0da6, 0x675a1011, 0x791d4014, 0x7ddc5da3,
    0x709f7b7a, 0x745e66cd, 0x9823b6e0, 0x9ce2ab57, 0x91a18d8e, 0x95609039,
    0x8b27c03c, 0x8fe6dd8b, 0x82a5fb52, 0x8664e6e5, 0xbe2b5b58, 0xbaea46ef,
    0xb7a96036, 0xb3687d81, 0xad2f2d84, 0xa9ee3033, 0xa4ad16ea, 0xa06c0b5d,
    0xd4326d90, 0xd0f37027, 0xddb056fe, 0xd9714b49, 0xc7361b4c, 0xc3f706fb,
    0xceb42022, 0xca753d95, 0xf23a8028, 0xf6fb9d9f, 0xfbb8bb46, 0xff79a6f1,
    0xe13ef6f4, 0xe5ffeb43, 0xe8bccd9a, 0xec7dd02d, 0x34867077, 0x30476dc0,
    0x3d044b19, 0x39c556ae, 0x278206ab, 0x23431b1c, 0x2e003dc5, 0x2ac12072,
    0x128e9dcf, 0x164f8078, 0x1b0ca6a1, 0x1fcdbb16, 0x018aeb13, 0x054bf6a4,
    0x0808d07d, 0x0cc9cdca, 0x7897ab07, 0x7c56b6b0, 0x71159069, 0x75d48dde,
    0x6b93dddb, 0x6f52c06c, 0x6211e6b5, 0x66d0fb02, 0x5e9f46bf, 0x5a5e5b08,
    0x571d7dd1, 0x53dc6066, 0x4d9b3063, 0x495a2dd4, 0x44190b0d, 0x40d816ba,
    0xaca5c697, 0xa864db20, 0xa527fdf9, 0xa1e6e04e, 0xbfa1b04b, 0xbb60adfc,
    0xb6238b25, 0xb2e29692, 0x8aad2b2f, 0x8e6c3698, 0x832f1041, 0x87ee0df6,
    0x99a95df3, 0x9d684044, 0x902b669d, 0x94ea7b2a, 0xe0b41de7, 0xe4750050,
    0xe9362689, 0xedf73b3e, 0xf3b06b3b, 0xf771768c, 0xfa325055, 0xfef34de2,
    0xc6bcf05f, 0xc27dede8, 0xcf3ecb31, 0xcbffd686, 0xd5b88683, 0xd1799b34,
    0xdc3abded, 0xd8fba05a, 0x690ce0ee, 0x6dcdfd59, 0x608edb80, 0x644fc637,
    0x7a089632, 0x7ec98b85, 0x738aad5c, 0x774bb0eb, 0x4f040d56, 0x4bc510e1,
    0x46863638, 0x42472b8f, 0x5c007b8a, 0x58c1663d, 0x558240e4, 0x51435d53,
    0x251d3b9e, 0x21dc2629, 0x2c9f00f0, 0x285e1d47, 0x36194d42, 0x32d850f5,
    0x3f9b762c, 0x3b5a6b9b, 0x0315d626, 0x07d4cb91, 0x0a97ed48, 0x0e56f0ff,
    0x1011a0fa, 0x14d0bd4d, 0x19939b94, 0x1d528623, 0xf12f560e, 0xf5ee4bb9,
    0xf8ad6d60, 0xfc6c70d7, 0xe22b20d2, 0xe6ea3d65, 0xeba91bbc, 0xef68060b,
    0xd727bbb6, 0xd3e6a601, 0xdea580d8, 0xda649d6f, 0xc423cd6a, 0xc0e2d0dd,
    0xcda1f604, 0xc960ebb3, 0xbd3e8d7e, 0xb9ff90c9, 0xb4bcb610, 0xb07daba7,
    0xae3afba2, 0xaafbe615, 0xa7b8c0cc, 0xa379dd7b, 0x9b3660c6, 0x9ff77d71,
    0x92b45ba8, 0x9675461f, 0x8832161a, 0x8cf30bad, 0x81b02d74, 0x857130c3,
    0x5d8a9099, 0x594b8d2e, 0x5408abf7, 0x50c9b640, 0x4e8ee645, 0x4a4ffbf2,
    0x470cdd2b, 0x43cdc09c, 0x7b827d21, 0x7f436096, 0x7200464f, 0x76c15bf8,
    0x68860bfd, 0x6c47164a, 0x61043093, 0x65c52d24, 0x119b4be9, 0x155a565e,
    0x18197087, 0x1cd86d30, 0x029f3d35, 0x065e2082, 0x0b1d065b, 0x0fdc1bec,
    0x3793a651, 0x3352bbe6, 0x3e119d3f, 0x3ad08088, 0x2497d08d, 0x2056cd3a,
    0x2d15ebe3, 0x29d4f654, 0xc5a92679, 0xc1683bce, 0xcc2b1d17, 0xc8ea00a0,
    0xd6ad50a5, 0xd26c4d12, 0xdf2f6bcb, 0xdbee767c, 0xe3a1cbc1, 0xe760d676,
    0xea23f0af, 0xeee2ed18, 0xf0a5bd1d, 0xf464a0aa, 0xf9278673, 0xfde69bc4,
    0x89b8fd09, 0x8d79e0be, 0x803ac667, 0x84fbdbd0, 0x9abc8bd5, 0x9e7d9662,
    0x933eb0bb, 0x97ffad0c, 0xafb010b1, 0xab710d06, 0xa6322bdf, 0xa2f33668,
    0xbcb4666d, 0xb8757bda, 0xb5365d03, 0xb1f740b4,
};

static uint32_t page_crc(const uint8_t *data, size_t len)
{
    uint32_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc = crc << 8 ^ crc_table[(crc >> 24 ^ data[i]) & 0xff];
    }
    return crc;
}

esp_err_t aka_vbs_ogg_init(aka_vbs_ogg_t *ogg, aka_src_t *src)
{
    *ogg = (aka_vbs_ogg_t){
        .src = src,
        .page = aka_vbs_alloc(PAGE_BYTES_MAX),
        .assembly = aka_vbs_alloc(ASSEMBLY_BYTES),
    };
    return ogg->page != NULL && ogg->assembly != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

void aka_vbs_ogg_free_buffers(aka_vbs_ogg_t *ogg)
{
    heap_caps_free(ogg->page);
    heap_caps_free(ogg->assembly);
    ogg->page = NULL;
    ogg->assembly = NULL;
}

// Exactly len bytes, or ESP_ERR_INVALID_SIZE.
static esp_err_t read_exact(aka_src_t *src, uint8_t *buffer, size_t len)
{
    size_t got = 0;
    const esp_err_t err = aka_src_read_full(src, buffer, len, &got);
    if (err != ESP_OK) {
        return err;
    }
    return got == len ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t aka_vbs_ogg_load(aka_vbs_ogg_t *ogg)
{
    uint8_t *page = ogg->page;
    ogg->loaded = false;
    ogg->offset = ogg->src->tell(ogg->src);
    size_t got = 0;
    esp_err_t err = aka_src_read_full(ogg->src, page, HEADER_BYTES, &got);
    if (err != ESP_OK) {
        return err;
    }
    if (got == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    if (memcmp(page, AKA_VBS_OGG_MAGIC, got < MAGIC_BYTES ? got : MAGIC_BYTES) != 0) {
        return ESP_FAIL;
    }
    if (got < HEADER_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (page[4] != 0) { // the only version there is
        return ESP_FAIL;
    }
    const unsigned segments = page[26];
    err = read_exact(ogg->src, page + HEADER_BYTES, segments);
    if (err != ESP_OK) {
        return err;
    }
    size_t body = 0;
    for (unsigned i = 0; i < segments; i++) {
        body += page[HEADER_BYTES + i];
    }
    err = read_exact(ogg->src, page + HEADER_BYTES + segments, body);
    if (err != ESP_OK) {
        return err;
    }
    const uint32_t stored = aka_vbs_le32(page + CHECKSUM_AT);
    memset(page + CHECKSUM_AT, 0, CHECKSUM_BYTES);
    if (page_crc(page, HEADER_BYTES + segments + body) != stored) {
        return ESP_FAIL;
    }
    ogg->loaded = true;
    ogg->flags = page[5];
    ogg->granule = (int64_t)aka_vbs_le64(page + 6);
    ogg->serial = aka_vbs_le32(page + 14);
    ogg->sequence = aka_vbs_le32(page + 18);
    ogg->segments = segments;
    ogg->segment = 0;
    ogg->body = HEADER_BYTES + segments;
    return ESP_OK;
}

// Loads the next page of the chosen stream.
static esp_err_t next_page(aka_vbs_ogg_t *ogg)
{
    for (;;) {
        const esp_err_t err = aka_vbs_ogg_load(ogg);
        if (err != ESP_OK) {
            return err;
        }
        if (ogg->chosen && ogg->serial != ogg->stream) {
            continue; // a stream that is played alongside ours
        }
        if (ogg->counting && ogg->sequence != ogg->next_sequence) {
            ogg->loaded = false;
            return ESP_FAIL; // a page is missing
        }
        ogg->counting = ogg->chosen;
        ogg->next_sequence = ogg->sequence + 1;
        return ESP_OK;
    }
}

// The segments of the current page up to the end of a packet. False if the
// packet goes on on the next page.
static bool take_segments(aka_vbs_ogg_t *ogg, size_t *len)
{
    *len = 0;
    while (ogg->segment < ogg->segments) {
        const uint8_t size = ogg->page[HEADER_BYTES + ogg->segment++];
        *len += size;
        ogg->body += size;
        if (size < SEGMENT_FULL) {
            return true;
        }
    }
    return false;
}

static bool packet_ends_later_on_page(const aka_vbs_ogg_t *ogg)
{
    for (unsigned i = ogg->segment; i < ogg->segments; i++) {
        if (ogg->page[HEADER_BYTES + i] < SEGMENT_FULL) {
            return true;
        }
    }
    return false;
}

// Moves on to the page that holds the next segment. `assembling` says whether a
// packet is waiting for its rest.
static esp_err_t turn_page(aka_vbs_ogg_t *ogg, bool assembling)
{
    const esp_err_t err = next_page(ogg);
    if (err != ESP_OK) {
        // Without the page that ends it, the stream was cut.
        return err == ESP_ERR_NOT_FOUND ? ESP_ERR_INVALID_SIZE : err;
    }
    const bool continued = (ogg->flags & FLAG_CONTINUED) != 0;
    if (assembling && !continued) {
        return ESP_FAIL;
    }
    if (!assembling && continued) { // the start of it was skipped by a seek
        size_t rest = 0;
        take_segments(ogg, &rest);
    }
    return ESP_OK;
}

esp_err_t aka_vbs_ogg_packet(aka_vbs_ogg_t *ogg, bool keep, aka_vbs_ogg_packet_t *packet)
{
    *packet = (aka_vbs_ogg_packet_t){.granule = -1};
    size_t len = 0;
    bool assembling = false;
    for (;;) {
        if (!ogg->loaded || ogg->segment >= ogg->segments) {
            if (ogg->loaded && ogg->chosen && (ogg->flags & FLAG_EOS) != 0) {
                packet->end = true;
                return assembling ? ESP_FAIL : ESP_OK;
            }
            const esp_err_t err = turn_page(ogg, assembling);
            if (err != ESP_OK) {
                return err;
            }
            continue;
        }
        const size_t start = ogg->body;
        size_t part = 0;
        const bool complete = take_segments(ogg, &part);
        if (complete && !assembling) {
            packet->data = keep ? ogg->page + start : NULL;
            len = part;
            break;
        }
        if (keep) {
            if (part > ASSEMBLY_BYTES - len) {
                return ESP_ERR_NOT_SUPPORTED;
            }
            memcpy(ogg->assembly + len, ogg->page + start, part);
        }
        len += part;
        assembling = true;
        if (complete) {
            packet->data = keep ? ogg->assembly : NULL;
            break;
        }
    }
    packet->len = len;
    if (!packet_ends_later_on_page(ogg)) {
        packet->granule = ogg->granule;
        packet->last = (ogg->flags & FLAG_EOS) != 0;
    }
    return ESP_OK;
}

bool aka_vbs_ogg_page_is_last(const aka_vbs_ogg_t *ogg)
{
    return ogg->loaded && (ogg->flags & FLAG_EOS) != 0;
}

esp_err_t aka_vbs_ogg_fill(aka_vbs_ogg_t *ogg)
{
    while (!ogg->loaded || ogg->segment >= ogg->segments) {
        if (aka_vbs_ogg_page_is_last(ogg)) {
            return ESP_OK; // the stream is over
        }
        const esp_err_t err = turn_page(ogg, false);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

aka_vbs_ogg_mark_t aka_vbs_ogg_mark(const aka_vbs_ogg_t *ogg)
{
    return (aka_vbs_ogg_mark_t){
        .offset = ogg->offset, .sequence = ogg->sequence, .segment = ogg->segment};
}

esp_err_t aka_vbs_ogg_return(aka_vbs_ogg_t *ogg, const aka_vbs_ogg_mark_t *mark)
{
    ogg->loaded = false;
    ogg->counting = true;
    ogg->next_sequence = mark->sequence;
    esp_err_t err = aka_src_seek_to(ogg->src, mark->offset);
    if (err != ESP_OK || mark->segment == 0) {
        return err; // the next call for a packet loads the page
    }
    err = next_page(ogg);
    if (err != ESP_OK) {
        return err == ESP_ERR_NOT_FOUND ? ESP_ERR_INVALID_SIZE : err;
    }
    while (ogg->segment < mark->segment && ogg->segment < ogg->segments) {
        ogg->body += ogg->page[HEADER_BYTES + ogg->segment++];
    }
    return ESP_OK;
}

void aka_vbs_ogg_page_packets(const aka_vbs_ogg_t *ogg,
                              void (*fn)(void *context, const uint8_t *data, size_t len),
                              void *context)
{
    if (!ogg->loaded) {
        return;
    }
    size_t start = ogg->body;
    size_t len = 0;
    for (unsigned i = ogg->segment; i < ogg->segments; i++) {
        const uint8_t size = ogg->page[HEADER_BYTES + i];
        len += size;
        if (size < SEGMENT_FULL) {
            fn(context, ogg->page + start, len);
            start += len;
            len = 0;
        }
    }
}

// Moves the source to the next "OggS" at or behind `from`, before `limit`.
static esp_err_t scan(aka_vbs_ogg_t *ogg, uint64_t from, uint64_t limit, uint64_t *at)
{
    while (from < limit) {
        esp_err_t err = aka_src_seek_to(ogg->src, from);
        if (err != ESP_OK) {
            return err == ESP_ERR_INVALID_SIZE ? ESP_ERR_NOT_FOUND : err;
        }
        size_t got = 0;
        err = aka_src_read_full(ogg->src, ogg->page, SCAN_BYTES, &got);
        if (err != ESP_OK) {
            return err;
        }
        if (got < MAGIC_BYTES) {
            break;
        }
        for (size_t i = 0; i + MAGIC_BYTES <= got && from + i < limit; i++) {
            if (memcmp(ogg->page + i, AKA_VBS_OGG_MAGIC, MAGIC_BYTES) == 0) {
                *at = from + i;
                return aka_src_seek_to(ogg->src, *at);
            }
        }
        from += got - (MAGIC_BYTES - 1); // the magic may straddle two reads
    }
    return ESP_ERR_NOT_FOUND;
}

// Counts one false start of a page at `at`; false once there are too many.
static bool waste(aka_vbs_ogg_t *ogg, uint64_t at)
{
    const uint64_t end = ogg->src->tell(ogg->src);
    ogg->wasted += SCAN_BYTES + (end > at ? (size_t)(end - at) : 0);
    return ogg->wasted <= WASTE_BYTES_MAX;
}

esp_err_t aka_vbs_ogg_find(aka_vbs_ogg_t *ogg, uint64_t from, uint64_t limit,
                           aka_vbs_ogg_found_t *found)
{
    for (;;) {
        uint64_t at = 0;
        esp_err_t err = scan(ogg, from, limit, &at);
        ogg->loaded = false;
        if (err != ESP_OK) {
            return err;
        }
        err = aka_vbs_ogg_load(ogg);
        if (err == ESP_FAIL && ogg->src->tell(ogg->src) <= at) {
            return ESP_FAIL; // the source failed, not the page
        }
        if (err != ESP_OK && !waste(ogg, at)) {
            return ESP_FAIL;
        }
        if (err == ESP_OK && ogg->serial == ogg->stream && ogg->granule >= 0) {
            *found = (aka_vbs_ogg_found_t){
                .after = {.offset = ogg->src->tell(ogg->src), .sequence = ogg->sequence + 1},
                .granule = ogg->granule,
                .last = (ogg->flags & FLAG_EOS) != 0,
            };
            ogg->loaded = false;
            return ESP_OK;
        }
        ogg->loaded = false;
        from = err == ESP_OK ? ogg->src->tell(ogg->src) : at + 1;
    }
}

// Takes the header at walk->at into account. *length is that of its page.
static esp_err_t walk_page(aka_vbs_ogg_t *ogg, aka_vbs_ogg_walk_t *walk, uint64_t *length)
{
    uint8_t *page = ogg->page;
    esp_err_t err = aka_src_seek_to(ogg->src, walk->at);
    size_t got = 0;
    if (err == ESP_OK) {
        err = aka_src_read_full(ogg->src, page, HEADER_BYTES, &got);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (got < HEADER_BYTES || memcmp(page, AKA_VBS_OGG_MAGIC, MAGIC_BYTES) != 0 || page[4] != 0) {
        return ESP_ERR_NOT_FOUND;
    }
    const unsigned segments = page[26];
    err = read_exact(ogg->src, page + HEADER_BYTES, segments);
    if (err != ESP_OK) {
        return err == ESP_ERR_INVALID_SIZE ? ESP_ERR_NOT_FOUND : err;
    }
    *length = HEADER_BYTES + segments;
    for (unsigned i = 0; i < segments; i++) {
        *length += page[HEADER_BYTES + i];
    }
    if (aka_vbs_le32(page + 14) != ogg->stream) {
        return ESP_OK;
    }
    const int64_t sequence = aka_vbs_le32(page + 18);
    const int64_t granule = (int64_t)aka_vbs_le64(page + 6);
    // Numbers or positions that start again are another stream's.
    if ((page[5] & AKA_VBS_OGG_BOS) != 0 || sequence <= walk->sequence
        || (granule >= 0 && granule < walk->granule)) {
        walk->end = walk->at;
        return ESP_OK;
    }
    walk->sequence = sequence;
    walk->granule = granule >= 0 ? granule : walk->granule;
    if ((page[5] & FLAG_EOS) != 0) {
        walk->end = walk->at + *length;
    }
    return ESP_OK;
}

esp_err_t aka_vbs_ogg_walk(aka_vbs_ogg_t *ogg, aka_vbs_ogg_walk_t *walk, uint64_t upto)
{
    ogg->loaded = false;
    while (walk->at < upto && walk->at < walk->end) {
        uint64_t length = 0;
        esp_err_t err = walk_page(ogg, walk, &length);
        if (err == ESP_OK) {
            walk->at += length;
            continue;
        }
        if (err != ESP_ERR_NOT_FOUND) {
            return err;
        }
        // Damage, or the end of the file: on to what looks like a page.
        if (!waste(ogg, walk->at)) {
            return ESP_FAIL;
        }
        err = scan(ogg, walk->at + 1, upto, &walk->at);
        if (err == ESP_ERR_NOT_FOUND) {
            walk->at = upto;
        } else if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}
