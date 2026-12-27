idf_component_register(SRCS
        spk_chain.c
        spk_chapters.c
        spk_chapters_cue.c
        spk_chapters_id3.c
        spk_chapters_mp4.c
        spk_console.c
        spk_engine.c
        spk_hooks.c
        spk_keys.c
        spk_library.c
        spk_path.c
        spk_port.c
        spk_store.c
        spk_stretch.c
    INCLUDE_DIRS include
    REQUIRES aka_player
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_audio aka_codec aka_console aka_core aka_dsp aka_sd aka_tags
        esp_event esp_timer)

# Sample loops; the default debug build is too slow for them.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# TEMPORARY (ticket 048): private headers of aka_dsp (the transform that the
# speed stage chains in front of the stretcher) and of aka_player (the track
# that is heard). Added here because idf_component_register warns
# about another component's folder.
target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../aka_dsp"
                                                    "${COMPONENT_DIR}/../aka_player")

# spk_hooks.c sees every track that starts to be heard, and every next/previous.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_player_track_duration_ms"
                      "-Wl,--wrap=aka_session_cmd")
