#!/usr/bin/env bash
# Runs an installed Linux Shipping game the way a clean machine would: from its copied folder, in a bare
# ubuntu:26.04 container that has only Mesa's Vulkan drivers and the packages games/README.md lists for a
# Linux folder ("Shipping a game", the table's "Ubuntu package" column).
#
#   tools/run-installed-game.sh <folder>
#
# <folder> is what `cmake --install` of a Shipping build lays out, build/export/linux-clang-shipping/<Name>/.
# It is mounted read-only and nothing else from this machine goes in. The game renders 60 frames headless on
# lavapipe (VK_DRIVER_FILES names its ICD). Fails when
#   - the folder holds anything but <Name>, <Name>.pak and shaders/,
#   - the game exits non-zero (a library the container lacks fails its start),
#   - or it logs a [warn], [error] or [fatal] line.
# Needs docker and network access for apt. CI's `Linux (release)` job runs it (.github/workflows/build.yml).

set -euo pipefail

image=ubuntu:26.04
frames=60

if [[ $# -ne 1 || ! -d "$1" ]]; then
    echo "usage: tools/run-installed-game.sh <installed game folder>" >&2
    exit 2
fi
folder=$(cd "$1" && pwd)
name=$(basename "$folder")
readme="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/games/README.md"

# The folder is the game, its pak and the compiled shaders; anything else would ship with it.
extra=$(find "$folder" -mindepth 1 -maxdepth 1 ! \( -type f -name "$name" \) ! \( -type f -name "$name.pak" \) \
    ! \( -type d -name shaders \))
if [[ -n "$extra" ]]; then
    echo "error: the installed $name/ holds more than $name, $name.pak and shaders/:" >&2
    sed 's/^/  /' <<<"$extra" >&2
    exit 1
fi

# The table that follows the header row naming "Ubuntu package": its last column, one or more packages per row.
read -r -a packages <<<"$(awk '
    /^\|.*Ubuntu package/ { table = 1; next }
    table && /^\|/ {
        if ($0 ~ /^\|[ :-]*\|/) next
        n = split($0, cell, "|")
        p = cell[n - 1]
        gsub(/[`,]/, " ", p)
        printf "%s ", p
        next
    }
    table { exit }
' "$readme")"
if [[ ${#packages[@]} -eq 0 ]]; then
    echo "error: found no \"Ubuntu package\" table in $readme" >&2
    exit 1
fi

if command -v objdump >/dev/null; then
    echo "$name needs (NEEDED): $(objdump -p "$folder/$name" | awk '/NEEDED/ { printf "%s ", $2 }')"
fi
echo "Running $name in $image with mesa-vulkan-drivers ${packages[*]}"

# apt's output goes to stderr, the game's to stdout, so only the game's lines are checked. A failed setup exits with
# 200, which tells it apart from the game's own exit; a stalled mirror fails at apt's timeouts (retries first).
setup_failed=200
inner='
set -uo pipefail
apt=(-o Acquire::Retries=3 -o Acquire::http::Timeout=30 -o Acquire::https::Timeout=30)
{
    apt-get "${apt[@]}" update &&
        DEBIAN_FRONTEND=noninteractive apt-get "${apt[@]}" install -y --no-install-recommends mesa-vulkan-drivers "$@"
} >&2 || exit 200
VK_DRIVER_FILES=$(find /usr/share/vulkan/icd.d -name "lvp_icd*.json" -print -quit)
if [[ -z "$VK_DRIVER_FILES" ]]; then
    echo "error: no lavapipe ICD in the container" >&2
    exit 200
fi
export VK_DRIVER_FILES
exec "/game/$GAME" --headless --frames "$FRAMES" 2>&1
'
log=$(mktemp)
trap 'rm -f "$log"' EXIT
set +e
docker run --rm -e GAME="$name" -e FRAMES="$frames" -v "$folder:/game:ro" "$image" \
    bash -c "$inner" bash "${packages[@]}" | tee "$log"
status=${PIPESTATUS[0]}
set -e

failed=0
if [[ $status -eq $setup_failed ]]; then
    echo "error: setting up $image failed (apt or the lavapipe ICD, above)" >&2
    failed=1
elif [[ $status -ne 0 ]]; then
    echo "error: $name exited with $status in $image" >&2
    failed=1
fi
if grep -E '^\[(warn|error|fatal)\]' "$log" >/dev/null; then
    echo "error: $name logged a warning or error in $image:" >&2
    grep -E '^\[(warn|error|fatal)\]' "$log" | sed 's/^/  /' >&2
    failed=1
fi
exit $failed
