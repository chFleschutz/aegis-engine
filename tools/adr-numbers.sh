#!/usr/bin/env bash
# Keeps the numbers of docs/adr/ unique, also between milestones that run at the same time.
#
#   tools/adr-numbers.sh          fails when two ADRs of this checkout share a number (CI runs it)
#   tools/adr-numbers.sh --next   prints the number for a new ADR: one past the highest in this
#                                 checkout, on origin's main and on its milestone/* branches

set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

# The numbers of the ADR paths on stdin, one per line.
numbers() {
    sed -n -E 's|^docs/adr/([0-9]{4})-.*\.md$|\1|p'
}

case "${1:-}" in
    "")
        repeated=$(printf '%s\n' docs/adr/*.md | numbers | sort | uniq -d)
        if [[ -n "$repeated" ]]; then
            for number in $repeated; do
                echo "error: two ADRs have the number $number:" docs/adr/"$number"-*.md >&2
            done
            echo "       The one that merges later takes the number of tools/adr-numbers.sh --next;" >&2
            echo "       rename it in docs/adr/README.md and where it is cited too" >&2
            exit 1
        fi
        ;;
    --next)
        git fetch --quiet --prune --no-recurse-submodules origin
        highest=$({
            printf '%s\n' docs/adr/*.md
            git for-each-ref --format='%(refname)' refs/remotes/origin/main refs/remotes/origin/milestone |
                while read -r ref; do
                    git ls-tree --name-only "$ref" docs/adr/
                done
        } | numbers | sort -n | tail -n 1)
        printf '%04d\n' "$((10#$highest + 1))"
        ;;
    *)
        sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'
        exit 2
        ;;
esac
