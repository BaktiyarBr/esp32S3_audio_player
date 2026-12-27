// The chapter marks of a spoken file: the chapter track or Nero `chpl` list of
// an M4B/MP4, the CHAP frames of an MP3, or a CUE sheet beside the file.
// Plain C, tested on the host. Reads the card.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define SPK_CHAPTER_TITLE_BYTES 48 // with the terminator
#define SPK_CHAPTERS_MAX 512
#define SPK_CHAPTER_RESTART_MS 3000 // further in, "previous" restarts the chapter

typedef struct {
    uint32_t start_ms;
    char title[SPK_CHAPTER_TITLE_BYTES]; // UTF-8, "" if it has none
} spk_chapter_t;

// Up to `max` chapters of the file, sorted by start; 0: it has none.
size_t spk_chapters_read(const char *path, spk_chapter_t *out, size_t max);

// The chapter that `position_ms` lies in, -1 before the first one.
int spk_chapter_at(const spk_chapter_t *chapters, size_t count, uint32_t position_ms);
// The chapter to go to, or -1 if there is none. A negative `step` is "previous":
// the start of this chapter if it is more than 3 s in, else the one before.
int spk_chapter_step(const spk_chapter_t *chapters, size_t count, uint32_t position_ms,
                     int step);

// ---- the parsers (spk_chapters_mp4.c, _id3.c, _cue.c), unsorted ----

#include <stdio.h>

size_t spk_chapters_mp4(FILE *file, spk_chapter_t *out, size_t max);
size_t spk_chapters_id3(FILE *file, spk_chapter_t *out, size_t max);
size_t spk_chapters_cue(const char *audio_path, spk_chapter_t *out, size_t max);

// Text of a title into UTF-8, cut between characters. `encoding` as in ID3v2:
// 0 Latin-1, 1 UTF-16 with byte order mark, 2 UTF-16BE, 3 UTF-8.
void spk_chapter_title(char *out, const uint8_t *text, size_t length, int encoding);
