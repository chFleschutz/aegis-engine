#!/usr/bin/env bash
# Removes a worktree created by tools/new-worktree.sh, after checking that nothing is lost.
#
#   tools/remove-worktree.sh <branch> [--delete-branch]
#
# Refuses if the worktree has uncommitted changes or commits that are not on its upstream. An
# upstream deleted by a merge (GitHub deletes merged head branches) counts as pushed when a remote
# branch contains the worktree's HEAD. Build output (ignored) is deleted with it. --delete-branch
# also deletes the local branch, which git only allows once it is merged.

set -euo pipefail

delete_branch=0
args=()
for arg in "$@"; do
    case "$arg" in
        --delete-branch) delete_branch=1 ;;
        *) args+=("$arg") ;;
    esac
done
if [[ ${#args[@]} -ne 1 ]]; then
    sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi
branch=${args[0]}

main=$(dirname "$(git rev-parse --path-format=absolute --git-common-dir)")
dir="$main/.claude/worktrees/${branch//\//-}"

if [[ ! -d "$dir" ]]; then
    echo "error: no worktree at $dir" >&2
    exit 1
fi
if [[ -n "$(git -C "$dir" status --porcelain)" ]]; then
    echo "error: $dir has uncommitted changes:" >&2
    git -C "$dir" status --short >&2
    exit 1
fi
if upstream=$(git -C "$dir" rev-parse --abbrev-ref --symbolic-full-name '@{upstream}' 2>/dev/null); then
    if [[ -n "$(git -C "$dir" log --oneline "$upstream..HEAD")" ]]; then
        echo "error: $branch has commits that are not pushed to $upstream" >&2
        exit 1
    fi
elif [[ -n "$(git -C "$dir" config "branch.$branch.merge" || true)" ]]; then
    git -C "$main" fetch -q origin
    if [[ -z "$(git -C "$dir" branch -r --contains HEAD)" ]]; then
        echo "error: $branch's upstream is gone and no remote branch contains its HEAD" >&2
        exit 1
    fi
    upstream_gone=1
else
    echo "error: $branch has no upstream; push it first or remove the worktree by hand" >&2
    exit 1
fi

# --force is needed because the worktree contains submodules; the checks above stand in for it.
if ! git -C "$main" worktree remove --force "$dir"; then
    echo "error: a process still holds $dir (on Windows: the worktree's Claude session, a build or" >&2
    echo "an editor); close it and run this again" >&2
    exit 1
fi
if [[ $delete_branch -eq 1 ]]; then
    # git's own merge test compares against the main checkout's HEAD, which a branch merged into
    # another (a milestone branch) fails; the remote check above stands in for it.
    if [[ ${upstream_gone:-0} -eq 1 ]]; then
        git -C "$main" branch -D "$branch"
    else
        git -C "$main" branch -d "$branch"
    fi
fi
echo "Removed $dir"
