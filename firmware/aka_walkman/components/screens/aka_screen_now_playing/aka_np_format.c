// The strings of the now-playing screen. Plain C, tested on the host.
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_np_priv.h"

#define NAME_BYTES 8
#define HZ_PER_KHZ 1000u
#define HZ_PER_TENTH 100u
#define DSD_BITS_PER_FRAME 16u // of one DoP frame, at the carrier rate
#define CD_RATE 44100u
#define SECONDS_PER_MINUTE 60u
#define MINUTES_PER_HOUR 60u
#define SECONDS_PER_HOUR 3600u

// The session's "EXT bits/kHz", taken apart.
typedef struct {
    char name[NAME_BYTES]; // "" if the text has none
    unsigned bits;
    uint32_t hz;
} format_t;

static bool parse_format(const char *text, format_t *out)
{
    *out = (format_t){0};
    const char *space = strrchr(text, ' ');
    const char *numbers = space != NULL ? space + 1 : text;
    if (space != NULL) {
        const size_t length = (size_t)(space - text);
        if (length >= sizeof(out->name)) {
            return false;
        }
        memcpy(out->name, text, length);
    }
    if (!isdigit((unsigned char)numbers[0])) {
        return false;
    }
    char *end = NULL;
    out->bits = (unsigned)strtoul(numbers, &end, 10);
    if (*end != '/' || !isdigit((unsigned char)end[1])) {
        return false;
    }
    out->hz = (uint32_t)strtoul(end + 1, &end, 10) * HZ_PER_KHZ;
    if (*end == '.' && isdigit((unsigned char)end[1])) {
        out->hz += (uint32_t)(end[1] - '0') * HZ_PER_TENTH;
        end += 2;
    }
    return *end == '\0';
}

static bool is_one_of(const char *name, const char *const *names)
{
    for (; *names != NULL; names++) {
        if (strcmp(name, *names) == 0) {
            return true;
        }
    }
    return false;
}

// The name of the badge, and whether bits and rate say something about it.
static const char *codec_name(const char *extension, aka_np_kind_t kind, bool *lossless)
{
    static const char *const mp4[] = {"M4A", "MP4", "M4B", NULL};
    static const char *const lossy[] = {"MP3", "AAC", "OPUS", "VORBIS", "WMA", NULL};
    static const char *const aiff[] = {"AIFF", "AIF", "AIFC", NULL};
    static const char *const wav[] = {"WAV", "WAVE", NULL};
    static const char *const containers[] = {"OGG", "OGA", "MKA", NULL};

    const char *name = extension;
    if (is_one_of(extension, mp4)) {
        name = kind == AKA_NP_KIND_ALAC ? "ALAC" : kind == AKA_NP_KIND_AAC ? "AAC" : extension;
    } else if (is_one_of(extension, containers)) {
        name = kind == AKA_NP_KIND_OPUS     ? "OPUS"
               : kind == AKA_NP_KIND_VORBIS ? "VORBIS"
               : kind == AKA_NP_KIND_FLAC   ? "FLAC"
                                            : extension;
    } else if (is_one_of(extension, aiff)) {
        name = "AIFF";
    } else if (is_one_of(extension, wav)) {
        name = "WAV";
    }
    // A container that was not looked into yet may hold a lossy codec: no numbers.
    *lossless = !is_one_of(name, lossy) && !is_one_of(name, mp4) && !is_one_of(name, containers);
    return name;
}

void aka_np_badge(char *out, size_t size, const char *format, aka_np_kind_t kind)
{
    format_t parsed;
    if (!parse_format(format, &parsed)) {
        snprintf(out, size, "%s", format);
        return;
    }
    if (strcmp(parsed.name, "DSF") == 0 || strcmp(parsed.name, "DFF") == 0) {
        // Played as DoP: the rate is the carrier's, 16 DSD bits a frame.
        snprintf(out, size, "DSD%" PRIu32, parsed.hz * DSD_BITS_PER_FRAME / CD_RATE);
        return;
    }
    bool lossless = false;
    const char *name = codec_name(parsed.name, kind, &lossless);
    if (!lossless) {
        snprintf(out, size, "%s", name);
        return;
    }
    snprintf(out, size, "%s%s%u/%" PRIu32, name, name[0] != '\0' ? " " : "", parsed.bits,
             parsed.hz / HZ_PER_KHZ);
}

void aka_np_time(char *out, size_t size, uint32_t seconds)
{
    const uint32_t hours = seconds / SECONDS_PER_HOUR;
    const uint32_t minutes = seconds / SECONDS_PER_MINUTE % MINUTES_PER_HOUR;
    const uint32_t rest = seconds % SECONDS_PER_MINUTE;
    if (hours > 0) {
        snprintf(out, size, "%" PRIu32 ":%02" PRIu32 ":%02" PRIu32, hours, minutes, rest);
    } else {
        snprintf(out, size, "%" PRIu32 ":%02" PRIu32, minutes, rest);
    }
}

void aka_np_split_badge(const char *badge, char *codec, char *bits, size_t size)
{
    const char *space = strrchr(badge, ' ');
    const char *last = space != NULL ? space + 1 : badge;
    // "24/96": bits and rate, else the whole of it names the codec.
    const bool numbers = isdigit((unsigned char)last[0]) && strchr(last, '/') != NULL;
    const size_t head = !numbers ? strlen(badge) : space != NULL ? (size_t)(space - badge) : 0;
    snprintf(codec, size, "%.*s", (int)head, badge);
    snprintf(bits, size, "%s", numbers ? last : "");
}
