idf_component_register(SRCS
        aka_inflate_rom.c
        aka_jpeg.c
        aka_jpeg_huff.c
        aka_jpeg_idct.c
        aka_jpeg_scan.c
        aka_png.c
        aka_tags.c
        aka_tags_ape.c
        aka_tags_console.c
        aka_tags_cover.c
        aka_tags_fields.c
        aka_tags_id3v1.c
        aka_tags_id3v2.c
        aka_tags_io.c
        aka_tags_mp4.c
        aka_tags_ogg.c
        aka_tags_port.c
        aka_tags_report.c
        aka_tags_text.c
        aka_tags_vorbis.c
        aka_thumb.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_codec aka_console esp_rom esp_timer)

# Pixel loops; the default debug build misses the cover decode time.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
