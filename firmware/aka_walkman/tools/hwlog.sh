#!/usr/bin/env bash
# Flash, reset and read the board while holding the board lock, so that agents
# in different worktrees never talk to it at the same time.
#
#   hwlog.sh [-f] <seconds> ["console line" ...]
#
# Exit codes: 0 done, 1 flash or serial failure, 2 usage, 3 NO_BOARD,
# 4 LOCK_TIMEOUT. HWLOG_LOCK_TIMEOUT sets the wait for the lock (default 120 s).
set -euo pipefail

readonly PORT=/dev/ttyUSB0
readonly DEFAULT_LOCK_TIMEOUT=120
readonly EXIT_USAGE=2 EXIT_NO_BOARD=3 EXIT_LOCK_TIMEOUT=4

usage() {
    echo 'usage: hwlog.sh [-f] <seconds> ["console line" ...]' >&2
    echo '  -f          flash this project first' >&2
    echo '  <seconds>   print the board output for this long after the reset' >&2
    echo '  "@wait N"   as a console line: send nothing, pause N seconds' >&2
    exit "$EXIT_USAGE"
}

flash=0
if [[ ${1:-} == -f ]]; then
    flash=1
    shift
fi
[[ ${1:-} =~ ^[0-9]+$ ]] || usage
seconds=$1
shift

tool_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
project_dir=$(dirname "$tool_dir")

# One lock file for all worktrees: it lives in the shared git directory.
lock_file=$(git -C "$project_dir" rev-parse --path-format=absolute --git-common-dir)/aka_walkman_ttyUSB0.lock
exec 9>>"$lock_file"
if ! flock -w "${HWLOG_LOCK_TIMEOUT:-$DEFAULT_LOCK_TIMEOUT}" 9; then
    echo LOCK_TIMEOUT
    exit "$EXIT_LOCK_TIMEOUT"
fi

if [[ ! -r $PORT || ! -w $PORT ]]; then
    echo NO_BOARD
    exit "$EXIT_NO_BOARD"
fi

# pyserial, esptool and idf.py come with ESP-IDF.
if ! command -v idf.py >/dev/null || ! python3 -c 'import serial' 2>/dev/null; then
    # shellcheck disable=SC1091
    . "${IDF_PATH:-$HOME/lib/esp-idf}/export.sh" >/dev/null 2>&1 || {
        echo 'hwlog: cannot load ESP-IDF (export.sh)' >&2
        exit 1
    }
fi

if ((flash)); then
    # stdout is reserved for what the board writes.
    # idf.py also exits 2 on failure, which here would mean a usage error.
    idf.py -C "$project_dir" -p "$PORT" flash >&2 || {
        echo 'hwlog: build or flash failed' >&2
        exit 1
    }
fi

exec python3 "$tool_dir/hwlog.py" "$PORT" "$seconds" "$@"
