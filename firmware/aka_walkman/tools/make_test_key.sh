#!/usr/bin/env bash
# Make a TEST key pair for signing updates. It is not secret: use your own key
# for a player you care about (docs/ota.md).
#
#   make_test_key.sh [-f] [key_dir]
#
# Writes <key_dir>/update_test_key.pem (private) and <key_dir>/update_pub.pem.
# -f replaces an earlier test pair. A public key that is not a test key is never
# replaced.
set -euo pipefail

readonly MARKER='AKA TEST KEY - not secret, replace with your own (docs/ota.md)'

force=0
if [[ ${1:-} == -f ]]; then
    force=1
    shift
fi
key_dir=${1:-$(dirname "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)")/keys}
private=$key_dir/update_test_key.pem
public=$key_dir/update_pub.pem

if [[ -e $public ]]; then
    if ! grep -q 'AKA TEST KEY' "$public"; then
        echo "make_test_key: $public is not a test key, not touching it" >&2
        exit 1
    fi
    if ((!force)); then
        echo "make_test_key: $public exists (use -f to replace the test pair)" >&2
        exit 1
    fi
fi

mkdir -p "$key_dir"
umask 077
{
    echo "$MARKER"
    openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256
} >"$private"
{
    echo "$MARKER"
    openssl pkey -in "$private" -pubout
} >"$public"
chmod 644 "$public"
echo "make_test_key: WARNING: wrote a TEST key pair to $key_dir. It is not secret." >&2
