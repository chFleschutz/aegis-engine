#!/usr/bin/env bash
# Lists, or with --delete deletes, the local branches that hold nothing origin lacks.
#
#   tools/prune-branches.sh [--delete] [--quiet]
#
#   --delete  delete them (git branch -D); without it, only list them
#   --quiet   print nothing but errors and a one-line count of what was deleted
#
# A branch qualifies when, after `git fetch --prune origin`, every commit on it is on some branch of
# origin (a pushed branch, or one whose PR merged into main or a milestone/* branch, since PRs land
# as merge commits), no worktree has it checked out, and it is not main. The desktop app keeps a
# session's branch when it archives the session and removes its worktree, so these pile up; the
# SessionStart hook (tools/session-start.sh) runs this with --delete once a day. A deleted branch's
# commits stay on origin; a branch with unpushed commits is never touched.

set -euo pipefail

delete=0
quiet=0
for arg in "$@"; do
    case "$arg" in
        --delete) delete=1 ;;
        --quiet) quiet=1 ;;
        *)
            sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'
            exit 2
            ;;
    esac
done

# Without a fresh, pruned view of origin, a branch GitHub deleted unmerged would still look pushed.
if ! timeout 60 git fetch --quiet --prune --no-recurse-submodules origin; then
    echo "warning: could not fetch origin; no branch pruned" >&2
    exit 0
fi

declare -A checked_out
while read -r key value; do
    if [[ "$key" == branch ]]; then
        checked_out[${value#refs/heads/}]=1
    fi
done < <(git worktree list --porcelain)

# Every commit reachable from a branch of origin, in one walk: a branch whose tip is among them has
# all its commits there too. One rev-list per branch takes a minute for 400 branches on Windows.
declare -A on_origin
while read -r commit; do
    on_origin[$commit]=1
done < <(git rev-list --remotes=origin)

prunable=()
while read -r branch tip; do
    if [[ "$branch" == main || -n "${checked_out[$branch]:-}" ]]; then
        continue
    fi
    if [[ -n "${on_origin[$tip]:-}" ]]; then
        prunable+=("$branch")
    fi
done < <(git for-each-ref --format='%(refname:short) %(objectname)' refs/heads)

if [[ $delete -eq 0 ]]; then
    printf '%s\n' "${prunable[@]}"
    if [[ $quiet -eq 0 ]]; then
        echo "${#prunable[@]} branches hold nothing origin lacks; --delete deletes them." >&2
    fi
    exit 0
fi

if [[ ${#prunable[@]} -eq 0 ]]; then
    exit 0
fi
# In batches, to stay under Windows' command line limit.
for ((i = 0; i < ${#prunable[@]}; i += 100)); do
    git branch --quiet -D "${prunable[@]:i:100}"
done
echo "Deleted ${#prunable[@]} local branches whose commits are all on origin (tools/prune-branches.sh)."
