#!/usr/bin/env bash
# Measures what an edit to one file rebuilds: builds the preset so the tree is up to date, touches
# the file, builds again with the wall time taken, and counts the outputs that build appended to
# build/<preset>/.ninja_log (`ninja -n` can't: it stops at the glob re-check and lists nothing else).
#
#   tools/measure-rebuild.sh <file> [--preset <preset>] [--runs <n>] [--no-touch] [--list]
#
#   --preset <preset>  build preset; default $AEGIS_PRESET, else windows-clang-debug on Windows and
#                      linux-clang-debug elsewhere (as tools/session-start.sh)
#   --runs <n>         repeat the touch and build n times and print each run's numbers (default 1)
#   --no-touch         skip the first build and the touch: only build and count. For an edit that
#                      changes content, made by hand on an up-to-date tree before running this.
#   --list             also print the path of every rebuilt object
#
# Prints, for each run, the objects (.obj/.o), BMIs (.pcm, .bmi for std), links (.exe/.lib/.dll on
# Windows; executables, .a and .so on Linux), everything else ("other": .modmap, .ddi, .dd, .json,
# .cmake, shaders, a CMake re-run) and the wall time; then, for the last run, one line per target
# (the path segment before `.dir/`) with its objects and BMIs, sorted by objects.

set -euo pipefail

usage() {
    sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

file=""
preset=${AEGIS_PRESET:-}
runs=1
touch_file=1
list=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --preset)
            [[ $# -ge 2 ]] || usage
            preset=$2
            shift 2
            ;;
        --runs)
            [[ $# -ge 2 && "$2" =~ ^[1-9][0-9]*$ ]] || usage
            runs=$2
            shift 2
            ;;
        --no-touch)
            touch_file=0
            shift
            ;;
        --list)
            list=1
            shift
            ;;
        -*) usage ;;
        *)
            [[ -z "$file" ]] || usage
            file=$1
            shift
            ;;
    esac
done
[[ -n "$file" ]] || usage
if [[ $touch_file -eq 0 && $runs -gt 1 ]]; then
    echo "measure-rebuild: --no-touch measures one build; --runs needs the touch" >&2
    exit 2
fi

if [[ -z "$preset" ]]; then
    case "$(uname -s)" in
        MINGW* | MSYS* | CYGWIN*) preset=windows-clang-debug ;;
        *) preset=linux-clang-debug ;;
    esac
fi

# The file is named relative to the caller's folder, or to the checkout's root.
if [[ ! -f "$file" ]]; then
    root=$(git rev-parse --show-toplevel)
    [[ -f "$root/$file" ]] || {
        echo "measure-rebuild: no file $file" >&2
        exit 2
    }
    file=$root/$file
fi
file=$(cd "$(dirname "$file")" && pwd)/$(basename "$file")
cd "$(git rev-parse --show-toplevel)"

build_dir=build/$preset
log=$build_dir/.ninja_log
if [[ ! -f "$build_dir/build.ninja" ]]; then
    echo "measure-rebuild: $build_dir isn't configured; run cmake --preset $preset first" >&2
    exit 1
fi
ninja=$(sed -n 's/^CMAKE_MAKE_PROGRAM:[A-Z]*=//p' "$build_dir/CMakeCache.txt")
ninja=${ninja:-ninja}

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

build() {
    if ! cmake --build --preset "$preset" >"$tmp/build.txt" 2>&1; then
        echo "measure-rebuild: the build failed; end of its output:" >&2
        tail -n 30 "$tmp/build.txt" >&2
        exit 1
    fi
}

now() { date +%s%N; }

if [[ $touch_file -eq 1 ]]; then
    echo "Bringing $preset up to date..."
    build
fi

for ((run = 1; run <= runs; run++)); do
    # Ninja recompacts a log with many stale entries when it loads it; do it now, so it doesn't
    # rewrite the log during the measured build.
    "$ninja" -C "$build_dir" -t recompact >/dev/null
    before=$(wc -l <"$log")
    if [[ $touch_file -eq 1 ]]; then
        touch "$file"
    fi
    start=$(now)
    build
    end=$(now)
    after=$(wc -l <"$log")
    if [[ $after -lt $before ]]; then
        echo "measure-rebuild: $log shrank during the build ($before -> $after lines); not counting" >&2
        exit 1
    fi
    tail -n "+$((before + 1))" "$log" | cut -f4 >"$tmp/outputs.txt"
    wall=$(awk -v s="$start" -v e="$end" 'BEGIN { printf "%.1f", (e - s) / 1e9 }')

    # One kind per output: object, bmi, link or other.
    awk '{
        path = $0
        name = path; sub(/.*\//, "", name)
        if (path ~ /\.(obj|o)$/) kind = "object"
        else if (path ~ /\.(pcm|bmi)$/) kind = "bmi"
        else if (path ~ /\.(exe|lib|dll|a|so)$/ || name !~ /\./) kind = "link"
        else kind = "other"
        target = "-"
        if (match(path, /[^\/]*\.dir\//)) target = substr(path, RSTART, RLENGTH - 5)
        print kind "\t" target "\t" path
    }' "$tmp/outputs.txt" >"$tmp/kinds.txt"

    count() { awk -F'\t' -v k="$1" '$1 == k { n++ } END { print n + 0 }' "$tmp/kinds.txt"; }
    echo "run $run: $(count object) objects, $(count bmi) BMIs, $(count link) links," \
        "$(count other) other, $wall s"
    if grep -qx 'build.ninja' "$tmp/outputs.txt"; then
        echo "  CMake re-ran during the build (build.ninja); its time is in the wall time"
    fi
done

echo
echo "Per target (run $runs): objects, BMIs"
awk -F'\t' '$2 != "-" && ($1 == "object" || $1 == "bmi") {
        targets[$2] = 1
        if ($1 == "object") objects[$2]++; else bmis[$2]++
    }
    END { for (t in targets) printf "%d\t%d\t%s\n", objects[t], bmis[t], t }' "$tmp/kinds.txt" |
    sort -t "$(printf '\t')" -k1,1nr -k2,2nr -k3,3 |
    awk -F'\t' '{ printf "  %5d %5d  %s\n", $1, $2, $3 }'

if [[ $list -eq 1 ]]; then
    echo
    echo "Rebuilt objects (run $runs):"
    awk -F'\t' '$1 == "object" { print "  " $3 }' "$tmp/kinds.txt" | sort
fi
