#!/usr/bin/env bash
# Checks that the samples commit the engine points at is on aegis-samples' main: a commit that only
# a branch there holds is lost to every engine checkout once that branch is deleted.
#
#   tools/check-samples-commit.sh [commit]
#
#   [commit]   the engine commit to check; default HEAD
#
# Needs no checkout of the samples: it asks GitHub through gh. CI runs it on every PR with code.

set -euo pipefail

cd "$(git rev-parse --show-toplevel)"
path=games/examples/project
sample=$(git rev-parse "${1:-HEAD}:$path")
url=$(git config --file .gitmodules submodule.samples.url)
repo=${url#https://github.com/}
repo=${repo%.git}

# Seen from main, a commit that main contains is "behind" it or "identical" to it.
if ! status=$(gh api "repos/$repo/compare/main...$sample" --jq .status); then
    echo "error: could not compare the samples commit $sample with $repo's main" >&2
    exit 1
fi
if [[ "$status" != behind && "$status" != identical ]]; then
    echo "error: the samples commit ${sample:0:7} ($path) is not on $repo's main." >&2
    echo "       Check it out there and push it with tools/push-samples.sh" >&2
    exit 1
fi
