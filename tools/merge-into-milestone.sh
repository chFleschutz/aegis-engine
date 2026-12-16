#!/usr/bin/env bash
# Merges an issue's PR into its milestone branch and closes the issue: the coordinator's one merge.
#
#   tools/merge-into-milestone.sh <pr> <issue>
#
# Refuses unless the PR's base is a milestone/* branch, it is not a draft, it merges cleanly, every
# check on its head commit passed and its body has the **Real GPU:** and **Spec check:** lines of
# the implement skill's template. Agents never merge into main (AGENTS.md); `gh pr merge` stays
# denied in .claude/settings.json, and this script is the narrow way around it.

set -euo pipefail

if [[ $# -ne 2 ]]; then
    sed -n '2,4p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi
pr=$1
issue=$2

read -r base draft state < <(gh pr view "$pr" --json baseRefName,isDraft,mergeStateStatus \
    --jq '"\(.baseRefName) \(.isDraft) \(.mergeStateStatus)"')

if [[ "$base" != milestone/* ]]; then
    echo "error: PR #$pr targets '$base', not a milestone/* branch" >&2
    exit 1
fi
if [[ "$draft" != false ]]; then
    echo "error: PR #$pr is a draft" >&2
    exit 1
fi
if [[ "$state" != CLEAN ]]; then
    echo "error: PR #$pr is $state, not CLEAN (behind, conflicting or checks not green)" >&2
    exit 1
fi
body=$(gh pr view "$pr" --json body --jq .body)
for line in '**Real GPU:**' '**Spec check:**'; do
    if [[ "$body" != *"$line"* ]]; then
        echo "error: PR #$pr's body has no $line line (.claude/skills/implement/SKILL.md, section 5)" >&2
        exit 1
    fi
done
# Exit status 0 only when every check passed (8: still pending).
if ! gh pr checks "$pr" >/dev/null; then
    echo "error: PR #$pr has checks that are failing or pending" >&2
    exit 1
fi

gh pr merge "$pr" --merge
gh issue close "$issue" --comment "Merged into \`$base\` by #$pr; reaches main with the milestone PR."
