#!/usr/bin/env bash
# Pushes the samples commit checked out in games/examples/project to aegis-samples' main.
#
#   tools/push-samples.sh
#
# Run it from a worktree of the engine once the samples change is committed on top of aegis-samples'
# main, then commit the submodule pointer in the engine (games/README.md, "The samples submodule").
# It only moves main forward: it refuses with uncommitted changes, or when the commit lacks some of
# main. A samples change takes no PR, so this is the one push to a main branch that agents make; the
# engine's own main stays closed to them (AGENTS.md).

set -euo pipefail

if [[ $# -ne 0 ]]; then
    sed -n '2,4p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi

cd "$(git rev-parse --show-toplevel)"
samples=games/examples/project

# In a submodule that isn't checked out, git works on the engine's repository instead: the URL check
# keeps this script from ever pushing the engine's main.
url=$(git config --file .gitmodules submodule.samples.url)
if [[ ! -e "$samples/.git" || "$(git -C "$samples" remote get-url --push origin)" != "$url" ]]; then
    echo "error: $samples is not a checkout of $url; run tools/init-submodules.sh" >&2
    exit 1
fi
if [[ -n "$(git -C "$samples" status --porcelain)" ]]; then
    echo "error: the samples have uncommitted changes:" >&2
    git -C "$samples" status --short >&2
    exit 1
fi

git -C "$samples" fetch --quiet origin main
main=$(git -C "$samples" rev-parse FETCH_HEAD)
commit=$(git -C "$samples" rev-parse HEAD)
if git -C "$samples" merge-base --is-ancestor "$commit" "$main"; then
    echo "aegis-samples' main already has ${commit:0:7}."
elif git -C "$samples" merge-base --is-ancestor "$main" "$commit"; then
    git -C "$samples" log --oneline "$main..$commit"
    # Without force, so a main that moved since the fetch refuses it.
    git -C "$samples" push --quiet origin "$commit:refs/heads/main"
    echo "Moved aegis-samples' main from ${main:0:7} to ${commit:0:7}."
else
    echo "error: ${commit:0:7} lacks commits of aegis-samples' main (${main:0:7}):" >&2
    git -C "$samples" log --oneline "$commit..$main" >&2
    echo "       put your commit on top of it (git -C $samples rebase $main) and try again" >&2
    exit 1
fi

if [[ "$(git rev-parse ":$samples")" != "$commit" ]]; then
    echo "The engine doesn't point at it yet: git add $samples, and commit."
fi
