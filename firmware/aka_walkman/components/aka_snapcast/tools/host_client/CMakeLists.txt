# The Snapcast client on this computer, against ../fake_snapserver.py. Not a
# part of the firmware or of the host tests:
#   cmake -S . -B <dir> && cmake --build <dir> -j4
cmake_minimum_required(VERSION 3.16)
project(snap_host_client C)

set(component "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(components "${component}/..")
set(codec "${components}/aka_codec")
set(flac "${components}/aka_codec_flac")
set(vorbis "${components}/aka_codec_vorbis")

file(GLOB opus_sources "${vorbis}/opus/celt/*.c" "${vorbis}/opus/silk/*.c" "${vorbis}/opus/src/*.c")
add_library(opus_host STATIC ${opus_sources})
target_include_directories(opus_host PRIVATE "${vorbis}/opus/include" "${vorbis}/opus/celt"
    "${vorbis}/opus/silk")
target_compile_options(opus_host PRIVATE -w -O2)
target_compile_definitions(opus_host PRIVATE OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API VAR_ARRAYS
    HAVE_LRINT HAVE_LRINTF HAVE_ALLOCA_H)

set(sources board.c "${codec}/aka_src.c" "${flac}/aka_flac_core.c" "${flac}/aka_flac_frames.c")
foreach(source clock decode find json mode net play proto resample session volume)
    list(APPEND sources "${component}/aka_snap_${source}.c")
endforeach()

add_executable(snap_host_client ${sources})
target_include_directories(snap_host_client PRIVATE stubs "${component}"
    "${codec}/host_tests/stubs" "${components}/../tests/host/stubs" "${codec}" "${codec}/include"
    "${flac}" "${flac}/include" "${flac}/vendor" "${vorbis}/opus/include"
    "${components}/aka_audio/include" "${components}/aka_core/include"
    "${components}/aka_dsp/include" "${components}/aka_mode/include"
    "${components}/aka_player/include" "${components}/aka_settings/include"
    "${components}/aka_ui/include" "${components}/aka_wifi/include")
target_compile_definitions(snap_host_client PRIVATE _GNU_SOURCE)
target_compile_options(snap_host_client PRIVATE -O2 -Wall -Wextra)
target_link_libraries(snap_host_client PRIVATE opus_host m pthread)
