#!/usr/bin/env bash
# Writes the reference pictures of the system screens again from the mock-up,
# design/lcd/.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
readonly render=../../../../../design/lcd/render.js

for look in tape type; do
    node "$render" "$look" splash >"${look}_splash.txt"
    node "$render" "$look" charge >"${look}_charging.txt"
    node "$render" "$look" update >"${look}_update.txt"
    node "$render" "$look" low >"${look}_low.txt"
    node render_rows.js "$look" >"${look}_sources.txt"
    # The last row chosen, the one that is not in the build.
    node render_rows.js "$look" 5 >"${look}_sources_na.txt"
done

# The needles at 0, 50 and 100 % of the levels, and the bars.
for level in 0 0.5 1; do
    bands="[$level,$level,$level,$level,$level,$level,$level,$level,$level,$level,$level,$level,$level,$level]"
    name=${level/0./}
    node "$render" tape meter 0 "{\"bands\":$bands,\"peaks\":$bands}" >"meter_$name.txt"
    node "$render" type meter 0 "{\"bands\":$bands,\"peaks\":$bands}" >"bars_$name.txt"
done
