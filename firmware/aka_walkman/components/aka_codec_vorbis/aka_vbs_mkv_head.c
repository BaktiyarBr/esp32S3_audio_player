// Plain C, tested on the host.
#include <string.h>

#include "aka_vbs_mkv.h"
#include "aka_vbs_priv.h"

#define ID_DOC_TYPE 0x4282u
#define ID_INFO 0x1549a966u
#define ID_TIMESTAMP_SCALE 0x2ad7b1u
#define ID_DURATION 0x4489u
#define ID_TRACKS 0x1654ae6bu
#define ID_TRACK_ENTRY 0xaeu
#define ID_TRACK_NUMBER 0xd7u
#define ID_TRACK_TYPE 0x83u
#define ID_CODEC_ID 0x86u
#define ID_CODEC_PRIVATE 0x63a2u
#define ID_CONTENT_ENCODINGS 0x6d80u
#define ID_CONTENT_ENCODING 0x6240u
#define ID_CONTENT_COMPRESSION 0x5034u
#define ID_CONTENT_ENCRYPTION 0x5035u
#define ID_COMPRESSION_ALGORITHM 0x4254u
#define ID_COMPRESSION_SETTINGS 0x4255u

#define TRACK_AUDIO 2
#define ALGORITHM_HEADER_STRIPPING 3
#define SCALE_DEFAULT_NS 1000000
#define NAME_BYTES_MAX 32
#define SETUP_BYTES_MAX (4 * 1024 * 1024)
#define XIPH_PACKETS 3 // the Vorbis headers in CodecPrivate

typedef struct {
    uint64_t number;
    uint64_t type;
    char codec[NAME_BYTES_MAX];
    uint8_t *setup;
    size_t setup_len;
    bool unreadable; // compressed or encrypted
    uint8_t strip[AKA_VBS_MKV_STRIP_MAX];
    size_t strip_len;
} entry_t;

typedef esp_err_t (*child_fn_t)(aka_src_t *src, const aka_vbs_element_t *child, void *context);

// Calls fn for every child of `parent`, with the source at the child's body.
static esp_err_t for_each_child(aka_src_t *src, const aka_vbs_element_t *parent, child_fn_t fn,
                                void *context)
{
    if (parent->end == AKA_VBS_EBML_UNKNOWN) {
        return ESP_FAIL;
    }
    while (src->tell(src) < parent->end) {
        aka_vbs_element_t child;
        esp_err_t err = aka_vbs_ebml_child(src, parent->end, &child);
        if (err == ESP_OK) {
            err = fn(src, &child, context);
        }
        if (err == ESP_OK) {
            err = aka_vbs_ebml_skip_to(src, child.end);
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

// A string element, cut to the buffer.
static esp_err_t read_name(aka_src_t *src, const aka_vbs_element_t *element, char *name)
{
    const uint64_t len = element->end - element->data;
    const size_t kept = len < NAME_BYTES_MAX ? (size_t)len : NAME_BYTES_MAX - 1;
    memset(name, 0, NAME_BYTES_MAX);
    return aka_vbs_ebml_bytes(src, name, kept);
}

static esp_err_t on_compression(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    entry_t *entry = context;
    if (child->id == ID_COMPRESSION_ALGORITHM) {
        uint64_t algorithm = 0;
        const esp_err_t err = aka_vbs_ebml_uint(src, child, &algorithm);
        entry->unreadable |= algorithm != ALGORITHM_HEADER_STRIPPING;
        return err;
    }
    if (child->id == ID_COMPRESSION_SETTINGS) {
        const uint64_t len = child->end - child->data;
        if (len > AKA_VBS_MKV_STRIP_MAX) {
            entry->unreadable = true;
            return ESP_OK;
        }
        entry->strip_len = (size_t)len;
        return aka_vbs_ebml_bytes(src, entry->strip, entry->strip_len);
    }
    return ESP_OK;
}

static esp_err_t on_encoding(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    entry_t *entry = context;
    if (child->id == ID_CONTENT_ENCRYPTION) {
        entry->unreadable = true;
    } else if (child->id == ID_CONTENT_COMPRESSION) {
        // Without an algorithm named, it is zlib.
        uint64_t end = child->end;
        bool named = false;
        aka_vbs_element_t setting;
        while (src->tell(src) < end) {
            esp_err_t err = aka_vbs_ebml_child(src, end, &setting);
            if (err == ESP_OK) {
                named |= setting.id == ID_COMPRESSION_ALGORITHM;
                err = on_compression(src, &setting, entry);
            }
            if (err == ESP_OK) {
                err = aka_vbs_ebml_skip_to(src, setting.end);
            }
            if (err != ESP_OK) {
                return err;
            }
        }
        entry->unreadable |= !named;
    }
    return ESP_OK;
}

static esp_err_t on_encodings(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    return child->id == ID_CONTENT_ENCODING ? for_each_child(src, child, on_encoding, context)
                                            : ESP_OK;
}

static esp_err_t read_setup(aka_src_t *src, const aka_vbs_element_t *element, entry_t *entry)
{
    const uint64_t len = element->end - element->data;
    if (len == 0 || len > SETUP_BYTES_MAX || entry->setup != NULL) {
        return ESP_FAIL;
    }
    entry->setup = aka_vbs_alloc((size_t)len);
    if (entry->setup == NULL) {
        return ESP_ERR_NO_MEM;
    }
    entry->setup_len = (size_t)len;
    return aka_vbs_ebml_bytes(src, entry->setup, entry->setup_len);
}

static esp_err_t on_track_field(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    entry_t *entry = context;
    switch (child->id) {
    case ID_TRACK_NUMBER:
        return aka_vbs_ebml_uint(src, child, &entry->number);
    case ID_TRACK_TYPE:
        return aka_vbs_ebml_uint(src, child, &entry->type);
    case ID_CODEC_ID:
        return read_name(src, child, entry->codec);
    case ID_CODEC_PRIVATE:
        return read_setup(src, child, entry);
    case ID_CONTENT_ENCODINGS:
        return for_each_child(src, child, on_encodings, entry);
    default:
        return ESP_OK;
    }
}

static bool format_of(const char *codec, aka_vbs_format_t *format)
{
    if (strcmp(codec, "A_FLAC") == 0) {
        *format = AKA_VBS_FLAC;
    } else if (strcmp(codec, "A_VORBIS") == 0) {
        *format = AKA_VBS_VORBIS;
    } else if (strcmp(codec, "A_OPUS") == 0) {
        *format = AKA_VBS_OPUS;
    } else {
        return false;
    }
    return true;
}

// Takes the first audio track that can be decoded.
static esp_err_t on_track(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    aka_vbs_mkv_head_t *head = context;
    if (child->id != ID_TRACK_ENTRY || head->track != 0) {
        return ESP_OK;
    }
    entry_t entry = {0};
    const esp_err_t err = for_each_child(src, child, on_track_field, &entry);
    aka_vbs_format_t format = AKA_VBS_FLAC;
    if (err == ESP_OK && entry.type == TRACK_AUDIO && entry.number != 0 && entry.setup != NULL
        && !entry.unreadable && format_of(entry.codec, &format)) {
        head->track = entry.number;
        head->format = format;
        head->setup = entry.setup;
        head->setup_len = entry.setup_len;
        head->strip_len = entry.strip_len;
        memcpy(head->strip, entry.strip, entry.strip_len);
        return ESP_OK;
    }
    heap_caps_free(entry.setup);
    return err;
}

static esp_err_t on_info(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    aka_vbs_mkv_head_t *head = context;
    if (child->id == ID_TIMESTAMP_SCALE) {
        return aka_vbs_ebml_uint(src, child, &head->scale_ns);
    }
    if (child->id == ID_DURATION) {
        return aka_vbs_ebml_float(src, child, &head->duration);
    }
    return ESP_OK;
}

static esp_err_t on_ebml_field(aka_src_t *src, const aka_vbs_element_t *child, void *context)
{
    if (child->id != ID_DOC_TYPE) {
        return ESP_OK;
    }
    bool *known = context;
    char name[NAME_BYTES_MAX];
    const esp_err_t err = read_name(src, child, name);
    *known = strcmp(name, "matroska") == 0 || strcmp(name, "webm") == 0;
    return err;
}

// The EBML header and the start of the segment.
static esp_err_t read_start(aka_src_t *src, aka_vbs_mkv_head_t *head)
{
    aka_vbs_element_t element;
    esp_err_t err = aka_vbs_ebml_next(src, &element);
    if (err != ESP_OK || element.id != AKA_VBS_MKV_EBML) {
        return err != ESP_OK ? err : ESP_FAIL;
    }
    bool known = false;
    err = for_each_child(src, &element, on_ebml_field, &known);
    if (err != ESP_OK || !known) {
        return err != ESP_OK ? err : ESP_ERR_NOT_SUPPORTED;
    }
    err = aka_vbs_ebml_next(src, &element);
    if (err != ESP_OK) {
        return err == ESP_ERR_NOT_FOUND ? ESP_ERR_INVALID_SIZE : err;
    }
    if (element.id != AKA_VBS_MKV_SEGMENT) {
        return ESP_FAIL;
    }
    head->segment_end = element.end;
    return ESP_OK;
}

esp_err_t aka_vbs_mkv_read_head(aka_src_t *src, aka_vbs_mkv_head_t *head)
{
    *head = (aka_vbs_mkv_head_t){.scale_ns = SCALE_DEFAULT_NS};
    esp_err_t err = read_start(src, head);
    while (err == ESP_OK) {
        const uint64_t at = src->tell(src);
        aka_vbs_element_t element;
        err = aka_vbs_ebml_next(src, &element);
        if (err != ESP_OK) {
            return err == ESP_ERR_NOT_FOUND ? ESP_ERR_INVALID_SIZE : err;
        }
        if (element.id == AKA_VBS_MKV_CLUSTER) {
            if (head->track == 0 || head->scale_ns == 0) {
                return ESP_ERR_NOT_SUPPORTED;
            }
            head->first_cluster = at;
            head->first_cluster_end = element.end;
            // A source that cannot go back stays at the cluster's body.
            return src->seekable ? src->seek(src, at) : ESP_OK;
        }
        if (element.id == ID_INFO) {
            err = for_each_child(src, &element, on_info, head);
        } else if (element.id == ID_TRACKS) {
            err = for_each_child(src, &element, on_track, head);
        }
        if (err == ESP_OK) {
            err = element.end == AKA_VBS_EBML_UNKNOWN ? ESP_FAIL
                                                      : aka_vbs_ebml_skip_to(src, element.end);
        }
    }
    return err;
}

// One size of the Xiph lacing: bytes of 255 are added up.
static bool xiph_size(const uint8_t *data, size_t len, size_t *at, size_t *size)
{
    *size = 0;
    while (*at < len) {
        const uint8_t byte = data[(*at)++];
        *size += byte;
        if (byte != 255) {
            return true;
        }
    }
    return false;
}

// CodecPrivate of a Vorbis track: the three header packets, laced.
static esp_err_t vorbis_setup(const aka_vbs_mkv_head_t *head, aka_vbs_setup_t *setup)
{
    const uint8_t *data = head->setup;
    const size_t len = head->setup_len;
    size_t at = 1;
    size_t identification = 0;
    size_t comment = 0;
    if (data[0] != XIPH_PACKETS - 1 || !xiph_size(data, len, &at, &identification)
        || !xiph_size(data, len, &at, &comment) || identification > len - at
        || comment >= len - at - identification) {
        return ESP_FAIL;
    }
    setup->head = data + at;
    setup->head_len = identification;
    setup->setup = data + at + identification + comment;
    setup->setup_len = len - at - identification - comment;
    return ESP_OK;
}

esp_err_t aka_vbs_mkv_setup(const aka_vbs_mkv_head_t *head, aka_vbs_setup_t *setup)
{
    *setup = (aka_vbs_setup_t){
        .format = head->format, .head = head->setup, .head_len = head->setup_len};
    return head->format == AKA_VBS_VORBIS ? vorbis_setup(head, setup) : ESP_OK;
}
