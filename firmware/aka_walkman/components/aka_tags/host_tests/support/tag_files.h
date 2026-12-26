// Builds tag blocks for the tests, byte by byte. Each function appends to a
// blob (audio_files.h).
#pragma once

#include <stdbool.h>

#include "audio_files.h"

// An ID3v2 frame: `flags` is the second flag byte; `size` is what the header
// says, 0 for the real length.
void put_frame(blob_t *frames, int version, const char *id, uint8_t flags, const void *body,
               size_t len, uint32_t size);
// A text frame: the encoding byte and then `len` bytes of text.
void put_text(blob_t *frames, int version, const char *id, uint8_t encoding, const void *text,
              size_t len);
// The same from a string, as ISO-8859-1.
void put_string(blob_t *frames, int version, const char *id, const char *text);
// An APIC frame with a JPEG or PNG.
void put_apic(blob_t *frames, int version, uint8_t type, const void *picture, size_t len);
// The tag around the frames.
void put_id3v2(blob_t *file, int version, uint8_t flags, const blob_t *frames);

// A Vorbis comment list of `count` "KEY=value" strings.
void put_comments(blob_t *out, const char *const *comments, int count);
// A FLAC metadata block header.
void put_flac_block(blob_t *file, int type, bool last, uint32_t length);
// A FLAC PICTURE block body that declares `declared` bytes of picture.
void put_flac_picture(blob_t *block, const void *picture, size_t len, uint32_t declared);
// The packet as Ogg pages of at most `segments` lacing values each.
void put_ogg_packet(blob_t *file, uint32_t serial, const void *packet, size_t len,
                    int segments);
// An MP4 atom.
void put_atom(blob_t *out, const char *type, const void *body, size_t len);
// An ilst item holding one data atom.
void put_item(blob_t *ilst, const char *type, uint32_t data_type, const void *value,
              size_t len);
// ftyp, then moov/udta/meta/ilst around the items.
void put_mp4(blob_t *file, const blob_t *ilst);
// An APEv2 tag of "key", "value" pairs.
void put_ape(blob_t *file, const char *const (*items)[2], int count);

// Makes `name` the working folder, so that tests run at the same time do not
// write over each other's files.
void enter_folder(const char *name);
