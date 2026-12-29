#!/usr/bin/env bash
# Writes the reference pictures of test_look.c again from the mock-up, design/lcd/.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
readonly render=../../../../../design/lcd/render.js

node render_type.js 'Teardrop' >type_teardrop.txt
node render_type.js 'Группа крови' >type_cyrillic.txt
node render_type.js 'Jóga' >type_joga.txt
node render_type.js '日本' >type_boxes.txt
for look in tape type; do
    node "$render" "$look" library 2 >"${look}_library.txt"
    node "$render" "$look" settings 0 >"${look}_settings.txt"
    node "$render" "$look" nocard >"${look}_nocard.txt"
    node "$render" "$look" confirm >"${look}_confirm.txt"
    node "$render" "$look" search 6 >"${look}_search.txt"
    node "$render" "$look" sleep >"${look}_sleep.txt"
    node "$render" "$look" menu >"${look}_menu.txt"
    node "$render" "$look" toast 0 '{"toast":"Locked"}' >"${look}_toast.txt"
done
