set(srcs "")
if(CONFIG_AKA_SCROBBLE)
    set(srcs aka_scrobble_api.c aka_scrobble_entry.c aka_scrobble_flush.c aka_scrobble_http.c
             aka_scrobble_mask.c aka_scrobble_md5.c aka_scrobble_net.c aka_scrobble_queue.c
             aka_scrobble_rule.c aka_scrobble_store.c aka_scrobble_task.c aka_scrobble_track.c)
endif()

# aka_scrobble_mask.c works on aka_console's line (its private header).
idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS . ../aka_console
    PRIV_REQUIRES aka_console aka_core aka_mode aka_player aka_power aka_settings aka_tags
                  aka_wifi esp_event esp_http_client esp_timer mbedtls)

if(CONFIG_AKA_SCROBBLE)
    # The console echoes what is typed, tokens included: aka_scrobble_mask.c
    # takes the value of a secret setting out of the line before it is echoed.
    target_link_libraries(${COMPONENT_LIB} INTERFACE
                          "-Wl,--wrap=aka_console_line_feed" "-u __wrap_aka_console_line_feed"
                          "-Wl,--wrap=aka_console_split" "-u __wrap_aka_console_split")
endif()
