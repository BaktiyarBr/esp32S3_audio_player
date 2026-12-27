idf_component_register(SRCS
        aka_lyrics_console.c
        aka_lyrics_doc.c
        aka_lyrics_id3.c
        aka_lyrics_load.c
        aka_lyrics_lrc.c
        aka_lyrics_port.c
        aka_lyrics_service.c
        aka_lyrics_text.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_console aka_core aka_player esp_event esp_timer)
