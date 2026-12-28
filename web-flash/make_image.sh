#!/usr/bin/env bash
# Put a whole flash image together for web-flash/index.html:
# aka_walkman_merged.bin next to this script, from address 0, with the
# bootloader, partition table, player, recovery app and assets.
#
#   make_image.sh [--no-recovery]
#
# Build both projects first (docs/building.md) and load ESP-IDF (export.sh).
# --no-recovery leaves the recovery app out: flashing such an image ERASES the
# recovery app on the player.
#
# Writing it replaces everything on the player, settings included.
set -euo pipefail

web=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
player=$web/../firmware/aka_walkman
recovery_bin=$web/../firmware/recovery/build/recovery.bin
image=$web/aka_walkman_merged.bin

die() {
    echo "make_image: $1" >&2
    exit 1
}

with_recovery=1
case ${1:-} in
    "") ;;
    --no-recovery) with_recovery=0 ;;
    *) die "usage: make_image.sh [--no-recovery]" ;;
esac

[[ -f $player/build/flash_args ]] || die "build the player first: firmware/aka_walkman, idf.py build"
((!with_recovery)) || [[ -f $recovery_bin ]] ||
    die "build the recovery app first: firmware/recovery, idf.py build"
python -c 'import esptool' 2>/dev/null || die "load ESP-IDF first (export.sh)"

# The player's files go where "idf.py flash" puts them (build/flash_args); the
# recovery app is the factory partition.
extra=()
if ((with_recovery)); then
    offset=$(awk -F, '$1 ~ /^recovery *$/ { gsub(/ /, "", $4); print $4 }' "$player/partitions.csv")
    [[ -n $offset ]] || die "no recovery partition in partitions.csv"
    extra=("$offset" "$recovery_bin")
else
    echo "make_image: WARNING: no recovery app in this image; flashing it erases the player's." >&2
fi

(cd "$player/build" &&
    python -m esptool --chip esp32s3 merge-bin -o "$image" @flash_args "${extra[@]}")

if grep -q 'AKA TEST KEY' "$player/keys/update_pub.pem" 2>/dev/null; then
    echo "make_image: WARNING: this image trusts a TEST KEY for updates (docs/ota.md)." >&2
fi
echo "make_image: wrote $image"
