#!/usr/bin/env bash
# Builds and unit-tests each commit of the current branch, oldest first, and prints one line per
# commit.
#
#   tools/check-commits.sh [base] [-- <ctest args>]
#
#   [base]         the commits after its merge-base with HEAD are checked; default origin/main
#                  (a milestone run passes origin/milestone/<slug>). A remote branch is fetched first.
#   <ctest args>   passed to `ctest --preset <preset> -LE device` after its own arguments. Label
#                  arguments (-L, -LE and their long forms) replace the default `-LE device`:
#                  `-- -LE flaky` runs the device tests too.
#
# Each commit is checked out detached (no commit is rewritten, so it is safe on a PR under review),
# with the checked-out submodules moved to the commit's gitlinks, then built and tested; the output
# goes to build/<preset>/check-commits/<short hash>.log. A commit prints `OK <hash> <subject>`, or
# `FAIL <hash> <subject>` with the build's first error or the failing tests' names and the log's
# path; the first failure stops the script with exit 1. It refuses a dirty tree (untracked files
# included: a build could pick them up) and always returns to the branch (or detached commit) it
# started on, also after a failure or Ctrl+C.
#
# The commits come from `git rev-list --first-parent`: a merge of the base into the branch is
# checked as one commit, not the base commits it brought in.
#
# Environment:
#   AEGIS_PRESET    build/test preset; default windows-clang-debug on Windows,
#                   linux-clang-debug elsewhere.

set -euo pipefail

# Switching commits rewrites this file, or deletes it in a commit that predates it, while bash still
# reads it line by line: run from a copy that nothing switches.
if [[ -z "${AEGIS_CHECK_COMMITS_COPY:-}" ]]; then
    copy=$(mktemp)
    cp "${BASH_SOURCE[0]}" "$copy"
    AEGIS_CHECK_COMMITS_COPY=$copy exec bash "$copy" "$@"
fi
trap 'rm -f "$AEGIS_CHECK_COMMITS_COPY"' EXIT

usage() {
    sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

base=origin/main
base_given=0
ctest_args=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --)
            shift
            ctest_args=("$@")
            break
            ;;
        -h | --help) usage ;;
        -*) usage ;;
        *)
            [[ $base_given -eq 0 ]] || usage
            base=$1
            base_given=1
            shift
            ;;
    esac
done

# Label arguments replace the default label filter: ctest ANDs -L with -LE, so `-L device` after
# `-LE device` would select nothing.
labels=(-LE device)
for arg in "${ctest_args[@]}"; do
    case "$arg" in
        -L | -LE | --label-regex | --label-exclude | --label-regex=* | --label-exclude=*) labels=() ;;
    esac
done

if [[ -z "${AEGIS_PRESET:-}" ]]; then
    case "$(uname -s)" in
        MINGW* | MSYS* | CYGWIN*) AEGIS_PRESET=windows-clang-debug ;;
        *) AEGIS_PRESET=linux-clang-debug ;;
    esac
fi
preset=$AEGIS_PRESET

top=$(git rev-parse --show-toplevel)
cd "$top"

if [[ ! -d "build/$preset" ]]; then
    echo "error: build/$preset does not exist; configure it first: cmake --preset $preset" >&2
    exit 1
fi
if [[ -n $(git status --porcelain) ]]; then
    echo "error: the working tree has changes; commit or remove them first:" >&2
    git status --short >&2
    exit 1
fi

if [[ "$base" == origin/* && "$base" != *[~^@:]* ]]; then
    git fetch --quiet origin "${base#origin/}"
fi
merge_base=$(git merge-base "$base" HEAD)
mapfile -t commits < <(git rev-list --reverse --first-parent "$merge_base..HEAD")
if [[ ${#commits[@]} -eq 0 ]]; then
    echo "nothing to check"
    exit 0
fi

logs=build/$preset/check-commits
mkdir -p "$logs"

# Moves every submodule checked out in this worktree to the commit HEAD records. --checkout also
# moves the opt-in samples (`update = none` in .gitmodules); a submodule this worktree hasn't
# checked out stays so, also when another checkout of the repository initialized it.
update_submodules() {
    local paths=() path
    while read -r _ path; do
        if [[ -e "$path/.git" ]] && git cat-file -e "HEAD:$path" 2>/dev/null; then
            paths+=("$path")
        fi
    done < <(git config --file .gitmodules --get-regexp '^submodule\..*\.path$' 2>/dev/null || true)
    if [[ ${#paths[@]} -gt 0 ]]; then
        git -c core.longpaths=true submodule update --quiet --checkout -- "${paths[@]}"
    fi
}

# Where to return: the branch, or the commit when HEAD was detached.
start_branch=$(git symbolic-ref --quiet --short HEAD || true)
start_commit=$(git rev-parse HEAD)

restore() {
    local status=$?
    set +e
    trap - EXIT
    trap '' INT TERM # A second Ctrl+C must not stop the way back halfway.
    local target=(--detach "$start_commit")
    if [[ -n "$start_branch" ]]; then
        target=("$start_branch")
    fi
    if ! git switch --quiet "${target[@]}" || ! update_submodules; then
        echo "error: could not return to ${start_branch:-$start_commit}; see git status" >&2
        [[ $status -ne 0 ]] || status=1
    fi
    rm -f "$AEGIS_CHECK_COMMITS_COPY"
    exit "$status"
}
trap restore EXIT
trap 'echo "interrupted" >&2; exit 130' INT
trap 'exit 143' TERM

# The build's first diagnostic: a compiler, linker, slangc or CMake error, else ninja's FAILED line.
first_build_error() {
    local log=$1 line
    line=$(grep -m1 -E 'error( [A-Z]*[0-9]+)?:|CMake Error' "$log" || true)
    if [[ -z "$line" ]]; then
        line=$(grep -m1 'FAILED:' "$log" || true)
    fi
    echo "${line:-(no error line; see the log)}"
}

# The names of the tests ctest's summary lists as failed, one per line.
failed_tests() {
    sed -n '/The following tests FAILED:/,$p' "$1" | sed -n -E 's/^[[:space:]]*[0-9]+ - (.*) \([^()]*\)([[:space:]].*)?$/\1/p'
}

for commit in "${commits[@]}"; do
    short=$(git rev-parse --short "$commit")
    subject=$(git log -1 --format=%s "$commit")
    log=$logs/$short.log
    : >"$log"

    if ! { git switch --quiet --detach "$commit" && update_submodules; } >>"$log" 2>&1; then
        echo "FAIL $short $subject"
        echo "  could not check it out: $(grep -m1 -E 'error|fatal' "$log" || true)"
        echo "  log: $log"
        exit 1
    fi
    if ! cmake --build --preset "$preset" >>"$log" 2>&1; then
        echo "FAIL $short $subject"
        echo "  build: $(first_build_error "$log")"
        echo "  log: $log"
        exit 1
    fi
    if ! ctest --preset "$preset" "${labels[@]}" "${ctest_args[@]}" >>"$log" 2>&1; then
        echo "FAIL $short $subject"
        tests=$(failed_tests "$log")
        if [[ -n "$tests" ]]; then
            while read -r test; do
                echo "  test: $test"
            done <<<"$tests"
        else
            echo "  ctest: $(tail -n 1 "$log")"
        fi
        echo "  log: $log"
        exit 1
    fi
    echo "OK $short $subject"
done
