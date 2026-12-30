#!/usr/bin/env bash
# Puts the worktree a desktop session started in on the branch of its work: renames the app's
# throwaway claude/... branch to <branch>, moves it to <base>, and checks out the submodules at the
# commits <base> records.
#
#   tools/start-branch.sh <branch> [base]
#
#   <branch>  e.g. fix/test-case-semicolon, or milestone/<slug> for a milestone's coordinator
#   [base]    start point; default origin/main. For a stacked PR, origin/<the branch it builds on>
#
# With origin/<branch> as <base> (a coordinator taking up its milestone branch), the branch tracks
# it, so `git pull --ff-only` and `git push` need no arguments. It is for the fresh worktree a session
# starts in, which the app removes when it archives the session, and for a coordinator's worktree
# whose milestone is done: it refuses on any branch but a claude/... one or a milestone/... one that
# origin no longer has (GitHub deletes it on the merge), with uncommitted changes, or when the branch
# has commits no branch on origin has. Outside a session, tools/new-worktree.sh makes a worktree.

set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi
branch=$1
base=${2:-origin/main}
tools=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

cd "$(git rev-parse --show-toplevel)"

current=$(git symbolic-ref --short -q HEAD || true)
if [[ "$current" == milestone/* ]]; then
    # Exit status 2: origin has no such branch. Any other failure (no network) says nothing about it.
    lookup=0
    git ls-remote --exit-code --heads origin "refs/heads/$current" >/dev/null || lookup=$?
    if [[ $lookup -ne 2 ]]; then
        echo "error: on $current, which origin still has or couldn't be asked about: it may be a" >&2
        echo "       running milestone's worktree. Make another one with" >&2
        echo "       tools/new-worktree.sh $branch $base" >&2
        exit 1
    fi
elif [[ "$current" != claude/* ]]; then
    echo "error: on ${current:-a detached HEAD}, not a claude/... branch the desktop app made;" >&2
    echo "       make a worktree with tools/new-worktree.sh $branch $base instead" >&2
    exit 1
fi
if [[ -n "$(git status --porcelain --untracked-files=no --ignore-submodules=all)" ]]; then
    echo "error: the worktree has uncommitted changes:" >&2
    git status --short --untracked-files=no --ignore-submodules=all >&2
    exit 1
fi

if [[ "$base" == origin/* ]]; then
    git fetch --quiet --no-recurse-submodules origin
fi
if ! git rev-parse --verify --quiet "$base^{commit}" >/dev/null; then
    echo "error: no commit $base" >&2
    exit 1
fi
if [[ -n "$(git rev-list -n 1 HEAD --not --remotes=origin)" ]]; then
    echo "error: $current has commits that no branch on origin has:" >&2
    git log --oneline HEAD --not --remotes=origin >&2
    exit 1
fi

# A local branch of that name left from an earlier session: drop it when origin has all of it and
# no worktree has it checked out.
if git show-ref --verify --quiet "refs/heads/$branch"; then
    holder=
    while read -r key value; do
        case "$key" in
            worktree) path=$value ;;
            branch) [[ "$value" == "refs/heads/$branch" ]] && holder=$path ;;
        esac
    done < <(git worktree list --porcelain)
    if [[ -n "$holder" ]]; then
        echo "error: $branch is checked out in $holder; archive that session, or run" >&2
        echo "       \`git -C $holder switch --detach\` there, and try again" >&2
        exit 1
    fi
    if [[ -n "$(git rev-list -n 1 "refs/heads/$branch" --not --remotes=origin)" ]]; then
        echo "error: a local $branch exists with commits that no branch on origin has:" >&2
        git log --oneline "refs/heads/$branch" --not --remotes=origin >&2
        exit 1
    fi
    git branch --quiet -D "$branch"
fi

git branch -m "$branch"
# --keep refuses rather than overwrite a local change; the checks above leave none to keep.
git reset --quiet --keep "$base"
if [[ "$base" == "origin/$branch" ]]; then
    git branch --quiet --set-upstream-to "$base"
else
    git branch --unset-upstream 2>/dev/null || true
fi

"$tools/init-submodules.sh" --quiet

echo "On $branch at $(git log -1 --format='%h %s')."
