#!/usr/bin/env bash
# Removes a worktree created by tools/new-worktree.sh, after checking that nothing is lost.
#
#   tools/remove-worktree.sh <branch> [--delete-branch]
#
# Refuses if the worktree has uncommitted changes, or if, after `git fetch --prune origin`, no
# branch on origin contains its HEAD: a pushed branch, or one whose PR merged into main or a
# milestone/* branch, passes even after GitHub deleted it. Build output (ignored) is deleted with
# it. --delete-branch also deletes the local branch (git branch -D, since its upstream may be gone).
# A removal that stopped halfway (a process held a file, the folder lost its .git) is finished on
# the next run, with the same check on the commits git still records for it.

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

# The HEAD git records for the worktree at $dir, also when its folder is half gone.
registered_head=
while read -r key value; do
    case "$key" in
        worktree) path=$value ;;
        HEAD) [[ "$path" == "$dir" ]] && registered_head=$value ;;
    esac
done < <(git -C "$main" worktree list --porcelain)

has_branch=0
if git -C "$main" show-ref --verify --quiet "refs/heads/$branch"; then
    has_branch=1
fi

# Intact: the folder still is a worktree git can read. Otherwise a removal stopped halfway: git
# deleted the folder's .git file (or the whole folder) and stopped on a file another process held.
intact=0
if [[ -e "$dir/.git" ]] && git -C "$dir" rev-parse --git-dir >/dev/null 2>&1; then
    intact=1
elif [[ ! -e "$dir" && -z "$registered_head" ]]; then
    echo "error: no worktree at $dir" >&2
    exit 1
fi

if [[ $intact -eq 1 && -n "$(git -C "$dir" status --porcelain)" ]]; then
    echo "error: $dir has uncommitted changes:" >&2
    git -C "$dir" status --short >&2
    exit 1
fi

# A failed fetch (offline) stops here with git's error; nothing is removed.
git -C "$main" fetch --quiet --prune --no-recurse-submodules origin
# PRs land as merge commits, so a merged branch's head stays reachable from its base. The branch is
# checked as well as HEAD: a worktree left detached elsewhere must not hide what -D would delete.
revs=()
if [[ -n "$registered_head" ]]; then
    revs+=("$registered_head")
fi
if [[ $has_branch -eq 1 ]]; then
    revs+=("refs/heads/$branch")
fi
for rev in "${revs[@]}"; do
    if [[ -z "$(git -C "$main" for-each-ref --contains "$rev" --format='%(refname)' refs/remotes/origin |
        grep -vx 'refs/remotes/origin/HEAD')" ]]; then
        echo "error: $branch has commits that no branch on origin has:" >&2
        git -C "$main" log --oneline "$rev" --not --remotes=origin >&2
        exit 1
    fi
done

held() {
    echo "error: a process still holds $dir (on Windows: the worktree's Claude session, a build or" >&2
    echo "an editor); close it and run this again" >&2
    exit 1
}
if [[ $intact -eq 1 ]]; then
    # --force is needed because the worktree contains submodules; the checks above stand in for it.
    git -C "$main" worktree remove --force "$dir" || held
else
    echo "Finishing the removal of $dir, which stopped halfway."
    if [[ -e "$dir" ]]; then
        rm -rf "$dir" || held
    fi
    git -C "$main" worktree prune
fi
if [[ $delete_branch -eq 1 && $has_branch -eq 1 ]]; then
    git -C "$main" branch -D "$branch"
fi
echo "Removed $dir"
