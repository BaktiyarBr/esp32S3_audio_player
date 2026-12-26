// Plain C, tested on the host.
#include <stdbool.h>
#include <stddef.h>
#include <strings.h>

#include "aka_player_trim.h"

// What a Layer III decoder adds in front of the encoder's delay (LAME's "529").
#define MP3_DECODER_DELAY 529

static bool is_mp3(const char *hint)
{
    return hint != NULL
           && (strcasecmp(hint, "mp3") == 0 || strcasecmp(hint, "audio/mpeg") == 0);
}

aka_player_trim_t aka_player_trim(const aka_codec_info_t *info, const char *hint)
{
    uint64_t lead = info->encoder_delay;
    uint64_t tail = info->encoder_padding;
    if (is_mp3(hint)) {
        // The sound comes out of the decoder that much later: the same number
        // of frames, moved, as far as the padding has room for it.
        const uint64_t late = tail < MP3_DECODER_DELAY ? tail : MP3_DECODER_DELAY;
        lead += late;
        tail -= late;
    }
    const uint64_t total = info->total_frames;
    if (total > 0 && lead + tail >= total) {
        return (aka_player_trim_t){0}; // the numbers cannot be right
    }
    const bool cut_end = total > 0 && tail > 0;
    return (aka_player_trim_t){.first = lead, .end = cut_end ? total - tail : 0};
}
