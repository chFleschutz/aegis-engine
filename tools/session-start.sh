#!/usr/bin/env bash
# Prepares the checkout a new Claude Code session starts in (the SessionStart hook in
# .claude/settings.json runs it): moves a fresh checkout and the main checkout to origin/main, checks
# out missing submodules, deletes merged local branches once a day (tools/prune-branches.sh), then
# configures the preset if it has no build directory yet. It does not build; that is left to the session.
#
#   tools/session-start.sh
#
# Prints nothing when there is nothing to do. Its output goes into the session's context, so a
# failed configure is reported there with the end of CMake's output instead of failing the hook.
#
# Run as the hook, it prepares the session's folder, the "cwd" of the hook's JSON input, not the
# folder it runs in: the desktop app starts a session in a .claude/worktrees/ worktree with the main
# checkout as the project root, so the hook runs in the main checkout, with CLAUDE_PROJECT_DIR naming
# it. Run by hand, it prepares the checkout it runs in.
#
# Environment:
#   AEGIS_PRESET    configure preset; default windows-clang-debug on Windows, linux-clang-debug
#                   elsewhere.

set -euo pipefail

# Moving the main checkout rewrites this file while bash still reads it: run from a copy.
if [[ -z "${AEGIS_SESSION_START_TOOLS:-}" ]]; then
    tools=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
    copy=$(mktemp)
    cp "${BASH_SOURCE[0]}" "$copy"
    AEGIS_SESSION_START_TOOLS=$tools exec bash "$copy" "$@"
fi
tools=$AEGIS_SESSION_START_TOOLS
unset AEGIS_SESSION_START_TOOLS
self=$0
log=
trap 'rm -f "$self" "$log"' EXIT

# Only a hook has CLAUDE_PROJECT_DIR set and its JSON input on stdin. No jq on Git Bash, so sed
# reads the field and undoes JSON's backslash escaping (Windows paths).
if [[ -n "${CLAUDE_PROJECT_DIR:-}" && ! -t 0 ]]; then
    cwd=$(tr -d '\n' | sed -n 's/.*"cwd"[[:space:]]*:[[:space:]]*"\(\([^"\\]\|\\.\)*\)".*/\1/p' |
        sed 's/\\\\/\\/g')
    if [[ -n "$cwd" ]]; then
        if command -v cygpath >/dev/null; then
            cwd=$(cygpath -u "$cwd")
        fi
        cd "$cwd"
    fi
fi

if [[ -z "${AEGIS_PRESET:-}" ]]; then
    case "$(uname -s)" in
        MINGW* | MSYS* | CYGWIN*) AEGIS_PRESET=windows-clang-debug ;;
        *) AEGIS_PRESET=linux-clang-debug ;;
    esac
fi

cd "$(git rev-parse --show-toplevel)"

# A fresh checkout (no commits of its own) can start from an old main: the desktop app cuts its
# worktrees from the local main, which nothing keeps current. Move it to origin/main before the
# first edit, so the code, AGENTS.md and the skills the session follows are today's. Only main and
# the app's throwaway claude/... branches move, and only without changes; others get a note. The
# fetch leaves the submodules out: fetching them too outlasts the timeout.
branch=$(git symbolic-ref --short -q HEAD || true)
fetched=0
if timeout 15 git fetch --quiet --no-recurse-submodules origin main 2>/dev/null; then
    fetched=1
fi
if [[ $fetched -eq 1 && -z "$(git log --oneline -1 origin/main..HEAD 2>/dev/null)" ]]; then
    behind=$(git rev-list --count HEAD..origin/main)
    if [[ "$behind" -gt 0 ]]; then
        if [[ "$branch" == main || "$branch" == claude/* ]] &&
            [[ -z "$(git status --porcelain --untracked-files=no --ignore-submodules=all)" ]] &&
            git merge --quiet --ff-only origin/main >/dev/null 2>&1; then
            echo "Moved $branch $behind commits forward to origin/main."
        else
            echo "HEAD is $behind commits behind origin/main and has none of its own: run"
            echo "\`git merge --ff-only origin/main\` before the first edit."
        fi
    fi
fi

# The desktop app reads the hooks, the skills and the project settings from the main checkout, also for
# a session in a worktree, so an old main checkout runs old ones. Move it along under the same
# conditions; when it can't move, say so only if the harness files differ.
main=$(dirname "$(git rev-parse --path-format=absolute --git-common-dir)")
if [[ $fetched -eq 1 && "$main" != "$(git rev-parse --show-toplevel)" ]] &&
    ! git -C "$main" merge-base --is-ancestor origin/main HEAD 2>/dev/null; then
    if [[ "$(git -C "$main" symbolic-ref --short -q HEAD)" == main ]] &&
        [[ -z "$(git -C "$main" status --porcelain --untracked-files=no --ignore-submodules=all)" ]] &&
        git -C "$main" merge --quiet --ff-only origin/main >/dev/null 2>&1; then
        echo "Moved the main checkout forward to origin/main."
        (cd "$main" && "$tools/init-submodules.sh" --quiet) || true
    elif ! git -C "$main" diff --quiet HEAD origin/main -- .claude tools; then
        echo "The main checkout ($main) lacks commits of origin/main and could not be moved (it has changes,"
        echo "commits of its own or another branch), so this session runs its older hooks and skills. Tell the owner."
    fi
fi

# After the move, so the submodules land on the commits the new HEAD records.
"$tools/init-submodules.sh" --quiet

# Archiving a session removes its worktree but keeps its branch: delete those once a day.
stamp="$(git rev-parse --path-format=absolute --git-common-dir)/aegis-branches-pruned"
if [[ ! -e "$stamp" ]] || (($(date +%s) - $(date -r "$stamp" +%s) > 86400)); then
    touch "$stamp"
    "$tools/prune-branches.sh" --delete --quiet || true
fi

# build.ninja is written only by a configure that succeeded, so a failed one is retried next time.
if [[ -e "build/$AEGIS_PRESET/build.ninja" ]]; then
    exit 0
fi

start=$(date +%s)
log=$(mktemp)
if cmake --preset "$AEGIS_PRESET" >"$log" 2>&1; then
    echo "Configured preset $AEGIS_PRESET in $(($(date +%s) - start)) s; not built yet."
else
    echo "Configuring preset $AEGIS_PRESET failed; run \`cmake --preset $AEGIS_PRESET\` again and"
    echo "fix it before building (see the Vulkan SDK notes in AGENTS.md). End of CMake's output:"
    tail -n 20 "$log"
fi
