#!/usr/bin/env bash
# Writes the reference pictures of the screens' host tests again from the
# mock-up, design/lcd/.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
readonly render=../../../../../design/lcd/render.js

for look in tape type; do
    node "$render" "$look" library 2 >"${look}_library.txt"
    node "$render" "$look" queue 0 >"${look}_queue.txt"
    node "$render" "$look" radio 1 >"${look}_stations.txt"
    node "$render" "$look" lyrics 0 '{"t":3}' >"${look}_lyrics.txt"
done
