#!/bin/sh
# The client on this computer against the fake server: connect, play, sync,
# volume, mute, server loss, reconnect, mDNS, an unknown codec.
#   sh proof.sh <folder for the build and the logs>     (about 2.5 minutes)
# Needs cmake, flac, ffmpeg, python3, avahi-publish-service and avahi-browse.
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?usage: proof.sh <folder>}
mkdir -p "$out" || exit 1
server="$here/../fake_snapserver.py"
cmake -S "$here" -B "$out/build" >"$out/cmake.log" 2>&1 || exit 1
cmake --build "$out/build" -j4 >"$out/build.log" 2>&1 || exit 1

# 1: FLAC by address. The player's clock runs 100 ppm slow.
python3 -B "$server" --codec flac --bind 127.0.0.1 \
    --script "8:volume 20,12:volume 90,18:mute,22:unmute,26:down,31:up,50:quit" \
    </dev/null >"$out/server-flac.log" 2>&1 &
sleep 1.5
SNAP_SERVER=127.0.0.1 SNAP_SECONDS=55 SNAP_PPM=-100 SNAP_SCRIPT="44:toggle,47:toggle" \
    timeout 80 "$out/build/snap_host_client" >"$out/client-flac.log" 2>&1
echo "flac: client rc=$?"
wait

# 2: Opus, found by mDNS, long enough for a statistics line, then a codec the
# client does not know. The player's clock runs 150 ppm fast.
python3 -B "$server" --codec opus --mdns --volume 25 --script "72:codec ogg,75:quit" \
    </dev/null >"$out/server-opus.log" 2>&1 &
sleep 1.5
env -u SNAP_SERVER SNAP_SECONDS=78 SNAP_PPM=150 SNAP_SCRIPT="10:volume 18" \
    timeout 100 "$out/build/snap_host_client" >"$out/client-opus.log" 2>&1
echo "opus: client rc=$?"
wait

# How far the clicks were heard from the server's time, per log pair.
for name in flac opus; do
    python3 -I "$here/clicks.py" "$out/client-$name.log" "$out/server-$name.log"
done
