// The lines of the `tags` command. Plain C, tested on the host.
#include <inttypes.h>

#include "aka_tags.h"
#include "aka_tags_report.h"
#include "esp_timer.h"

#define US_PER_MS 1000

static unsigned elapsed_ms(int64_t since)
{
    return (unsigned)((esp_timer_get_time() - since) / US_PER_MS);
}

static void print_tags(const aka_tags_t *tags, FILE *out)
{
    char year[8] = "";
    if (tags->year != 0) {
        snprintf(year, sizeof(year), "%u", (unsigned)tags->year);
    }
    fprintf(out, "tags: title=%s artist=%s album=%s track=%u/%u year=%s genre=%s\n", tags->title,
            tags->artist, tags->album, (unsigned)tags->track, (unsigned)tags->track_total, year,
            tags->genre);
    if (tags->corrupt) {
        fprintf(out, "tags: warn corrupt\n");
    }
}

static void print_cover(const aka_tags_cover_t *cover, FILE *out)
{
    if (cover->too_large) {
        fprintf(out, "cover: too large\n");
    }
    if (cover->source != AKA_TAGS_COVER_NONE) {
        fprintf(out, "cover: src=%s %dx%d crc32=%08" PRIx32 "\n",
                cover->source == AKA_TAGS_COVER_EMBEDDED ? "embedded" : "folder",
                AKA_TAGS_COVER_SIDE, AKA_TAGS_COVER_SIDE, cover->crc32);
    } else if (!cover->too_large) {
        fprintf(out, "cover: none\n");
    }
}

esp_err_t aka_tags_report(const char *path, FILE *out)
{
    aka_tags_t tags;
    int64_t start = esp_timer_get_time();
    esp_err_t err = aka_tags_read(path, &tags);
    if (err != ESP_OK) {
        return err;
    }
    const unsigned tags_ms = elapsed_ms(start);
    print_tags(&tags, out);
    fprintf(out, "tags: ms=%u\n", tags_ms);

    aka_tags_cover_t cover;
    start = esp_timer_get_time();
    err = aka_tags_cover(path, &tags, &cover);
    if (err != ESP_OK) {
        return err;
    }
    const unsigned cover_ms = elapsed_ms(start);
    print_cover(&cover, out);
    fprintf(out, "cover: ms=%u\n", cover_ms);
    return ESP_OK;
}
