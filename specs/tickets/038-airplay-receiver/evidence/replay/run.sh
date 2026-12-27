#!/bin/sh
# Replays a capture into upstream's playout engine on this computer.
#   python fake.py TONE.flac 60 RECORD_DELAY_MS REPLY_DELAY_MS out.csv   (a python with pyatv 0.18)
#   sh run.sh out.csv 6.3     (6.3: seconds from SETUP to the third NTP answer)
here=$(cd "$(dirname "$0")" && pwd)
U=$here/../../../../../firmware/aka_walkman/third_party/airplay-esp32/main/audio
cc -O1 -w -I"$here/stubs" -I"$U" "$here/replay.c" "$U/audio_engine_v2.c" "$U/audio_scheduler.c" \
  "$U/audio_timeline.c" "$U/audio_clock_map.c" "$U/audio_epoch.c" -o "${TMPDIR:-/tmp}/replay" &&
  "${TMPDIR:-/tmp}/replay" "$@"
