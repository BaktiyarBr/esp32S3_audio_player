#!/usr/bin/env bash
# Writes the reference pictures of the screen "now" again from the mock-up,
# design/lcd/.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
readonly render=../../../../../design/lcd/render.js

for look in tape type; do
    for track in 0 2 3; do
        node "$render" "$look" now 0 "{\"track\":$track,\"pos\":60}" >"${look}_${track}_playing.txt"
        node "$render" "$look" now 0 "{\"track\":$track,\"pos\":60,\"playing\":false}" \
            >"${look}_${track}_paused.txt"
        node "$render" "$look" now 0 "{\"track\":$track,\"pos\":60,\"locked\":true}" \
            >"${look}_${track}_locked.txt"
    done
    node "$render" "$look" card 0 '{"track":0,"pos":60}' >"${look}_card.txt"
    node "$render" "$look" volume >"${look}_volume.txt"
done

# The cassette with the reels at 8 angles of about a full turn, at three places
# of the tape. A track of 100 s: the position is the percentage.
for pos in 0 50 100; do
    for angle in 0 1 2 3 4 5 6 7; do
        node "$render" tape now 0 "{\"pos\":$pos,\"reel\":$angle.05,\"cur\":{\"title\":\"Teardrop\",\
\"artist\":\"Massive Attack\",\"dur\":100,\"codec\":\"FLAC\",\"bits\":\"24/96\"}}" \
            >"tape_reel_${pos}_${angle}.txt"
    done
done
