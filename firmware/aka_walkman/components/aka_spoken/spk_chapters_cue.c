// Chapters from a CUE sheet beside the file: "<name>.cue" or "<name>.<ext>.cue".
#include <ctype.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>

#include "spk_chapters.h"
#include "spk_path.h"

#define LINE_BYTES 600
#define FRAMES_PER_S 75

static FILE *open_sheet(const char *audio)
{
    char name[SPK_PATH_BYTES + 8];
    const char *slash = strrchr(audio, '/');
    const char *dot = strrchr(audio, '.');
    if (dot != NULL && (slash == NULL || dot > slash)) {
        snprintf(name, sizeof(name), "%.*s.cue", (int)(dot - audio), audio);
        FILE *file = fopen(name, "r");
        if (file != NULL) {
            return file;
        }
    }
    snprintf(name, sizeof(name), "%s.cue", audio);
    return fopen(name, "r");
}

// The rest of the line behind `keyword`, or NULL.
static const char *after(const char *line, const char *keyword)
{
    line += strncmp(line, "\xef\xbb\xbf", 3) == 0 ? 3 : 0; // byte order mark
    while (isspace((unsigned char)*line)) {
        line++;
    }
    const size_t n = strlen(keyword);
    if (strncasecmp(line, keyword, n) != 0 || !isspace((unsigned char)line[n])) {
        return NULL;
    }
    line += n;
    while (isspace((unsigned char)*line)) {
        line++;
    }
    return line;
}

// The text in quotes, or up to the end of the line.
static size_t quoted(const char *text, const char **start)
{
    const bool quote = *text == '"';
    *start = text + quote;
    const char *end = quote ? strchr(*start, '"') : NULL;
    return end != NULL ? (size_t)(end - *start) : strcspn(*start, "\r\n");
}

// Whether a FILE line names the audio file.
static bool names_file(const char *rest, const char *audio)
{
    const char *start;
    size_t n;
    if (*rest == '"') {
        n = quoted(rest, &start);
    } else {
        start = rest;
        n = strcspn(rest, " \t\r\n");
    }
    for (size_t i = n; i > 0; i--) {
        if (start[i - 1] == '/' || start[i - 1] == '\\') {
            start += i;
            n -= i;
            break;
        }
    }
    const char *slash = strrchr(audio, '/');
    const char *name = slash != NULL ? slash + 1 : audio;
    return strlen(name) == n && strncasecmp(name, start, n) == 0;
}

// How many FILE lines the sheet has: a sheet of one is about its audio file
// even if the name in it is another one.
static int files_of(FILE *sheet, char *line)
{
    int files = 0;
    while (fgets(line, LINE_BYTES, sheet) != NULL) {
        files += after(line, "FILE") != NULL;
    }
    rewind(sheet);
    return files;
}

size_t spk_chapters_cue(const char *audio_path, spk_chapter_t *out, size_t max)
{
    FILE *sheet = open_sheet(audio_path);
    if (sheet == NULL) {
        return 0;
    }
    char line[LINE_BYTES];
    const bool only = files_of(sheet, line) <= 1;
    bool ours = only;
    bool track = false;
    char title[SPK_CHAPTER_TITLE_BYTES] = "";
    size_t count = 0;
    while (count < max && fgets(line, sizeof(line), sheet) != NULL) {
        const char *rest = after(line, "FILE");
        if (rest != NULL) {
            ours = only || names_file(rest, audio_path);
            track = false;
        } else if (after(line, "TRACK") != NULL) {
            track = true;
            title[0] = '\0';
        } else if (track && (rest = after(line, "TITLE")) != NULL) {
            const char *start;
            const size_t n = quoted(rest, &start);
            spk_chapter_title(title, (const uint8_t *)start, n, 3);
        } else if (track && ours && (rest = after(line, "INDEX")) != NULL) {
            unsigned index = 0, minutes = 0, seconds = 0, frames = 0;
            if (sscanf(rest, "%u %u:%u:%u", &index, &minutes, &seconds, &frames) == 4 && index == 1
                && minutes < 60000 && seconds < 60 && frames < FRAMES_PER_S) {
                out[count].start_ms = (minutes * 60 + seconds) * 1000
                                      + frames * 1000 / FRAMES_PER_S;
                memcpy(out[count].title, title, sizeof(title));
                count++;
            }
        }
    }
    fclose(sheet);
    return count;
}
