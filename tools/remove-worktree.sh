#!/usr/bin/env bash
# Removes a worktree created by tools/new-worktree.sh, after checking that nothing is lost.
#
#   tools/remove-worktree.sh <branch> [--delete-branch]
#
# Refuses if the worktree has uncommitted changes, or if, after `git fetch --prune origin`, no
# branch on origin contains its HEAD: a pushed branch, or one whose PR merged into main or a
# milestone/* branch, passes even after GitHub deleted it. Build output (ignored) is deleted with
# it. --delete-branch also deletes the local branch (git branch -D, since its upstream may be gone).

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

# A failed fetch (offline) stops here with git's error; nothing is removed.
git -C "$dir" fetch --quiet --prune --no-recurse-submodules origin
# PRs land as merge commits, so a merged branch's head stays reachable from its base. The branch is
# checked as well as HEAD: a worktree left detached elsewhere must not hide what -D would delete.
for rev in HEAD "refs/heads/$branch"; do
    if [[ -z "$(git -C "$dir" for-each-ref --contains "$rev" --format='%(refname)' refs/remotes/origin |
        grep -vx 'refs/remotes/origin/HEAD')" ]]; then
        echo "error: $branch has commits that no branch on origin has:" >&2
        git -C "$dir" log --oneline "$rev" --not --remotes=origin >&2
        exit 1
    fi
done

# --force is needed because the worktree contains submodules; the checks above stand in for it.
if ! git -C "$main" worktree remove --force "$dir"; then
    echo "error: a process still holds $dir (on Windows: the worktree's Claude session, a build or" >&2
    echo "an editor); close it and run this again" >&2
    exit 1
fi
if [[ $delete_branch -eq 1 ]]; then
    git -C "$main" branch -D "$branch"
fi
echo "Removed $dir"
