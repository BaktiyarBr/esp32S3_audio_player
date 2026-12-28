// ID3v1 and the genre numbers it shares with ID3v2 and MP4. Plain C, tested on
// the host.
#include <stdio.h>
#include <string.h>

#include "aka_tags_priv.h"

#define ID3V1_BYTES 128
#define TEXT_BYTES 30

// The ID3v1 list with the Winamp additions.
static const char *const genres[] = {
    "Blues",
    "Classic Rock",
    "Country",
    "Dance",
    "Disco",
    "Funk",
    "Grunge",
    "Hip-Hop",
    "Jazz",
    "Metal",
    "New Age",
    "Oldies",
    "Other",
    "Pop",
    "R&B",
    "Rap",
    "Reggae",
    "Rock",
    "Techno",
    "Industrial",
    "Alternative",
    "Ska",
    "Death Metal",
    "Pranks",
    "Soundtrack",
    "Euro-Techno",
    "Ambient",
    "Trip-Hop",
    "Vocal",
    "Jazz+Funk",
    "Fusion",
    "Trance",
    "Classical",
    "Instrumental",
    "Acid",
    "House",
    "Game",
    "Sound Clip",
    "Gospel",
    "Noise",
    "Alternative Rock",
    "Bass",
    "Soul",
    "Punk",
    "Space",
    "Meditative",
    "Instrumental Pop",
    "Instrumental Rock",
    "Ethnic",
    "Gothic",
    "Darkwave",
    "Techno-Industrial",
    "Electronic",
    "Pop-Folk",
    "Eurodance",
    "Dream",
    "Southern Rock",
    "Comedy",
    "Cult",
    "Gangsta",
    "Top 40",
    "Christian Rap",
    "Pop/Funk",
    "Jungle",
    "Native American",
    "Cabaret",
    "New Wave",
    "Psychedelic",
    "Rave",
    "Showtunes",
    "Trailer",
    "Lo-Fi",
    "Tribal",
    "Acid Punk",
    "Acid Jazz",
    "Polka",
    "Retro",
    "Musical",
    "Rock & Roll",
    "Hard Rock",
    "Folk",
    "Folk-Rock",
    "National Folk",
    "Swing",
    "Fast Fusion",
    "Bebop",
    "Latin",
    "Revival",
    "Celtic",
    "Bluegrass",
    "Avantgarde",
    "Gothic Rock",
    "Progressive Rock",
    "Psychedelic Rock",
    "Symphonic Rock",
    "Slow Rock",
    "Big Band",
    "Chorus",
    "Easy Listening",
    "Acoustic",
    "Humour",
    "Speech",
    "Chanson",
    "Opera",
    "Chamber Music",
    "Sonata",
    "Symphony",
    "Booty Bass",
    "Primus",
    "Porn Groove",
    "Satire",
    "Slow Jam",
    "Club",
    "Tango",
    "Samba",
    "Folklore",
    "Ballad",
    "Power Ballad",
    "Rhythmic Soul",
    "Freestyle",
    "Duet",
    "Punk Rock",
    "Drum Solo",
    "A Cappella",
    "Euro-House",
    "Dance Hall",
    "Goa",
    "Drum & Bass",
    "Club-House",
    "Hardcore Techno",
    "Terror",
    "Indie",
    "BritPop",
    "Afro-Punk",
    "Polsk Punk",
    "Beat",
    "Christian Gangsta Rap",
    "Heavy Metal",
    "Black Metal",
    "Crossover",
    "Contemporary Christian",
    "Christian Rock",
    "Merengue",
    "Salsa",
    "Thrash Metal",
    "Anime",
    "JPop",
    "Synthpop",
};

const char *aka_id3_genre(unsigned number)
{
    return number < sizeof(genres) / sizeof(genres[0]) ? genres[number] : NULL;
}

static void latin1_field(char field[AKA_TAGS_TEXT_BYTES], const uint8_t *data)
{
    if (field[0] == '\0') {
        aka_text_decode(AKA_TEXT_LATIN1, data, TEXT_BYTES, field);
    }
}

// Year and track through the usual rules: the first value wins.
static void number_field(aka_tags_t *tags, const char *key, const uint8_t *data, size_t len)
{
    char text[8] = {0};
    memcpy(text, data, len < sizeof(text) ? len : sizeof(text) - 1);
    aka_field_apply(tags, key, text);
}

void aka_id3v1_parse(aka_file_t *file, aka_tags_t *tags)
{
    uint8_t tag[ID3V1_BYTES];
    if (file->size < ID3V1_BYTES
        || aka_file_read(file, file->size - ID3V1_BYTES, tag, sizeof(tag)) != sizeof(tag)
        || memcmp(tag, "TAG", 3) != 0) {
        return;
    }
    latin1_field(tags->title, tag + 3);
    latin1_field(tags->artist, tag + 33);
    latin1_field(tags->album, tag + 63);
    number_field(tags, "YEAR", tag + 93, 4);
    // ID3v1.1: a zero and then the track number end the comment.
    if (tag[125] == 0 && tag[126] != 0) {
        char track[4];
        snprintf(track, sizeof(track), "%u", tag[126]);
        aka_field_apply(tags, "TRACK", track);
    }
    const char *genre = aka_id3_genre(tag[127]);
    if (genre != NULL) {
        aka_field_text(tags->genre, genre);
    }
}
