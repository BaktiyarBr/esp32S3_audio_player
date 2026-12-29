idf_component_register(SRCS
        aka_np_cassette.c
        aka_np_draw.c
        aka_np_format.c
        aka_np_loud.c
        aka_np_marks.c
        aka_np_media.c
        aka_np_port.c
        aka_np_poster.c
        aka_np_screen.c
        aka_np_sniff.c
        aka_np_text.c
        aka_np_view.c
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_ble aka_codec aka_core aka_dsp aka_lcd aka_player aka_power aka_screen_extra
        aka_tags aka_ui
        esp_event)

# TEMPORARY (ticket 023), see aka_np_port.c: it sees every track the local
# player starts, for its path, which the tags and the cover are read from. The
# private header gives the signature, so that a change of it does not build.
target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../../aka_player")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_player_report_describe")
