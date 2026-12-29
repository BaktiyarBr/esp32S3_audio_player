#!/usr/bin/env bash
# Are the C sources in main/ and components/aka_* formatted as .clang-format says?
#
#   format_check.sh [--fix]
#
# Exit 0: all formatted. Exit 1: names every file that is not (--fix formats
# them instead and exits 0). Exit 2: clang-format is missing or failed.
# .clang-format-ignore lists what is left alone. CLANG_FORMAT names another
# clang-format; docs/building.md says which version the tree was formatted with.
set -euo pipefail

readonly EXPECTED_MAJOR=23
readonly JOBS=4

fix=0
case ${1:-} in
    "") ;;
    --fix) fix=1 ;;
    *)
        echo "usage: format_check.sh [--fix]" >&2
        exit 2
        ;;
esac

cd "$(dirname "${BASH_SOURCE[0]}")/.."
export CLANG_FORMAT=${CLANG_FORMAT:-clang-format}

if ! version=$("$CLANG_FORMAT" --version 2>/dev/null); then
    echo "format_check: $CLANG_FORMAT not found (docs/building.md)" >&2
    exit 2
fi
if [[ $version != *"version $EXPECTED_MAJOR."* ]]; then
    echo "format_check: warning: made for clang-format $EXPECTED_MAJOR, this is: $version" >&2
fi

ignored=()
while IFS= read -r line; do
    [[ -z $line || $line == \#* ]] || ignored+=("${line%/\*\*}")
done <.clang-format-ignore

is_ignored() {
    local entry
    for entry in "${ignored[@]}"; do
        [[ $1 == "$entry" || $1 == "$entry"/* ]] && return 0
    done
    return 1
}

folders=()
for folder in main components/aka_* components/screens/aka_*; do
    [[ -d $folder ]] && folders+=("$folder")
done

files=()
if ((${#folders[@]})); then
    while IFS= read -r -d '' file; do
        is_ignored "$file" || files+=("$file")
    done < <(find "${folders[@]}" -type f \
        \( -name '*.c' -o -name '*.h' -o -name '*.cpp' -o -name '*.hpp' \) -print0 | sort -z)
fi
if ((!${#files[@]})); then
    echo "format_check: no source files found" >&2
    exit 2
fi

if ((fix)); then
    printf '%s\0' "${files[@]}" | xargs -0 -n 20 -P "$JOBS" "$CLANG_FORMAT" --style=file -i ||
        exit 2
    echo "format_check: formatted ${#files[@]} files"
    exit 0
fi

SCRATCH=$(mktemp -d)
export SCRATCH
trap 'rm -rf "$SCRATCH"' EXIT

# One name per file that is not formatted. CR is looked for separately, so that
# CRLF is reported whatever clang-format makes of it.
# shellcheck disable=SC2016  # the inner shell expands its own arguments
if ! bad=$(printf '%s\0' "${files[@]}" | xargs -0 -n 1 -P "$JOBS" sh -c '
        if grep -q "$(printf "\r")" "$1"; then
            echo "$1: CRLF line endings"
        else
            "$CLANG_FORMAT" --style=file "$1" >"$SCRATCH/$$" || exit 255
            cmp -s "$SCRATCH/$$" "$1" || echo "$1"
            rm -f "$SCRATCH/$$"
        fi' sh); then
    echo "format_check: clang-format failed" >&2
    exit 2
fi

if [[ -n $bad ]]; then
    echo "format_check: not formatted:"
    sort <<<"$bad" | sed 's/^/  /'
    echo "format_check: $(wc -l <<<"$bad") of ${#files[@]} files; --fix formats them"
    exit 1
fi
echo "format_check: ${#files[@]} files formatted"
