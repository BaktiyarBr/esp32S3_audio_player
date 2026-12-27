# AirPlay receiver: airplay-esp32 (a pinned submodule in third_party/, outside
# components/ so that nothing of it is picked up by itself; docs/airplay.md) with the player's own output, decoders, network and platform layers around it.
set(srcs "")
set(includes "")

if(CONFIG_AKA_AIRPLAY)
    set(rel "../../third_party/airplay-esp32")
    set(up "${CMAKE_CURRENT_LIST_DIR}/${rel}")

    # A fresh clone or worktree has the folder but not yet its files.
    if(NOT EXISTS "${up}/main/CMakeLists.txt")
        execute_process(COMMAND git submodule update --init -- "${rel}"
                        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}")
        if(NOT EXISTS "${up}/main/CMakeLists.txt")
            message(FATAL_ERROR "aka_airplay: run `git submodule update --init` "
                                "in the repository, or set CONFIG_AKA_AIRPLAY=n")
        endif()
    endif()

    # Compiled as released.
    set(upstream_srcs
        main/alac_magic_cookie.c
        main/audio/audio_buffer.c
        main/audio/audio_clock_map.c
        main/audio/audio_crypto.c
        main/audio/audio_decode_worker.c
        main/audio/audio_engine_v2.c
        main/audio/audio_epoch.c
        main/audio/audio_scheduler.c
        main/audio/audio_stream.c
        main/audio/audio_stream_buffered.c
        main/audio/audio_stream_realtime.c
        main/audio/audio_timeline.c
        main/audio/audio_timing.c
        main/audio/rtp_resend.c
        main/hap/hap.c
        main/hap/hap_crypto.c
        main/hap/hap_pair_setup.c
        main/hap/hap_pair_verify.c
        main/hap/srp.c
        main/hap/tlv8.c
        main/network/mdns_airplay.c
        main/network/ntp_clock.c
        main/network/ptp_clock.c
        main/network/socket_utils.c
        main/plist/base64.c
        main/plist/bplist_builder.c
        main/plist/bplist_parser.c
        main/plist/plist_xml.c
        main/rtsp/rtsp_conn.c
        main/rtsp/rtsp_crypto.c
        main/rtsp/rtsp_fairplay.c
        main/rtsp/rtsp_message.c
        main/rtsp/rtsp_rsa.c
        main/rtsp/rtsp_server.c)
    list(TRANSFORM upstream_srcs PREPEND "${rel}/")

    # Compiled from a patched copy in the build folder; the submodule stays as it is.
    set(patched_srcs
        main/audio/audio_receiver.c
        main/dacp_client.c
        main/rtsp/rtsp_handlers.c)
    set(patched "")
    foreach(source ${patched_srcs})
        get_filename_component(name "${source}" NAME_WE)
        set(patch "${CMAKE_CURRENT_LIST_DIR}/patches/${name}.patch")
        set(out "${CMAKE_CURRENT_BINARY_DIR}/patched/${name}.c")
        list(APPEND patched "${out}")
        if(NOT CMAKE_BUILD_EARLY_EXPANSION)
            find_program(AKA_PATCH patch REQUIRED)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                         "${patch}" "${up}/${source}")
            file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/patched")
            # Written aside first, so that an unchanged file is not rebuilt.
            execute_process(COMMAND ${AKA_PATCH} -s -p1 -o "${out}.new" "${up}/${source}" "${patch}"
                            RESULT_VARIABLE failed)
            if(failed)
                message(FATAL_ERROR "aka_airplay: ${name}.patch does not apply to upstream")
            endif()
            configure_file("${out}.new" "${out}" COPYONLY)
        endif()
    endforeach()

    set(resampler ${rel}/components/audio-resampler/resampler.c)
    set(own_srcs
        aka_ap_ctrl.c
        aka_ap_decoder.c
        aka_ap_glue.c
        aka_ap_mode.c
        aka_ap_output.c
        aka_ap_port.c
        aka_ap_resample.c
        aka_ap_session.c
        aka_ap_volume.c
        aka_ap_wrap.c)
    set(srcs ${own_srcs} ${upstream_srcs} ${patched} ${resampler})

    # aka_codec_aac and aka_tags keep their decoders' headers to themselves.
    set(includes .
        ../aka_codec_aac
        ../aka_tags
        ${rel}/main
        ${rel}/main/audio
        ${rel}/main/hap
        ${rel}/main/network
        ${rel}/main/plist
        ${rel}/main/rtsp
        ${rel}/components/audio-resampler
        ${rel}/components/dac/include)
endif()

idf_component_register(SRCS ${srcs}
    LDFRAGMENTS linker.lf
    PRIV_INCLUDE_DIRS ${includes}
    PRIV_REQUIRES aka_audio aka_ble aka_codec aka_codec_aac aka_core aka_dsp aka_mode
                  aka_player aka_settings aka_tags aka_ui aka_wifi esp_app_format esp_event esp_http_client
                  esp_netif esp_timer esp_wifi libsodium lwip mbedtls mdns nvs_flash)

if(CONFIG_AKA_AIRPLAY AND NOT CMAKE_BUILD_EARLY_EXPANSION)
    # aka_ap_wrap.c makes way for the local player and keeps a sender's volume
    # out of the saved settings.
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=aka_player_output_open"
        "-Wl,--wrap=aka_settings_record_int"
        "-u __wrap_aka_player_output_open"
        "-u __wrap_aka_settings_record_int")

    # Sample loops and ciphers; the default debug build is too slow for them.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

    # Upstream's sources: their memory and tasks through aka_ap_port.h, warnings
    # and errors only in the log (their other lines name addresses of the
    # network), and their warnings left to them.
    set(foreign_options -w -include "${CMAKE_CURRENT_LIST_DIR}/aka_ap_port.h")
    set(foreign_definitions
        AKA_AP_REDIRECT
        LOG_LOCAL_LEVEL=2
        CONFIG_ENABLE_AIRPLAY_ARTWORK=1
        CONFIG_OUTPUT_SAMPLE_RATE_HZ=44100
        CONFIG_RESAMPLER_TAPS=48)
    set_source_files_properties(${upstream_srcs} ${patched} PROPERTIES
        COMPILE_OPTIONS "${foreign_options}"
        COMPILE_DEFINITIONS "${foreign_definitions}")
    set_source_files_properties(${resampler} PROPERTIES
        COMPILE_OPTIONS "${foreign_options};-O3;-ffast-math;-fsingle-precision-constant"
        COMPILE_DEFINITIONS "AKA_AP_REDIRECT")
endif()
