#!/usr/bin/env bash
# Merges an issue's PR into its milestone branch, closes the issue and ticks it in the milestone PR's
# ledger: the coordinator's one merge.
#
#   tools/merge-into-milestone.sh [--check] <pr> <issue>
#
#   --check   only report whether the PR passes the gate; exits 1 when it doesn't
#
# The gate: the PR's base is a milestone/* branch, it is not a draft, it merges cleanly, its branch
# contains the milestone branch's head (GitHub doesn't require that and calls a PR that is behind
# CLEAN), it contains no commit of an open PR below it, every check on its head commit passed, its
# body has the **Real GPU:** and **Spec check:** lines of the implement skill's template, and the
# issue has no needs-design label. Every point that fails is reported. Agents never merge into main
# (AGENTS.md); `gh pr merge` stays denied in .claude/settings.json, and this script is the narrow way
# around it.

set -euo pipefail

check_only=0
if [[ "${1:-}" == --check ]]; then
    check_only=1
    shift
fi
if [[ $# -ne 2 ]]; then
    sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi
pr=$1
issue=$2

read -r number base head draft state commit < <(gh pr view "$pr" \
    --json number,baseRefName,headRefName,isDraft,mergeStateStatus,headRefOid \
    --jq '"\(.number) \(.baseRefName) \(.headRefName) \(.isDraft) \(.mergeStateStatus) \(.headRefOid)"')

failures=0
fail() {
    echo "error: $1" >&2
    failures=$((failures + 1))
}

if [[ "$base" != milestone/* ]]; then
    fail "PR #$pr targets '$base', not a milestone/* branch"
fi
if [[ "$draft" != false ]]; then
    fail "PR #$pr is a draft"
fi
if [[ "$state" != CLEAN ]]; then
    fail "PR #$pr is $state, not CLEAN (conflicting, or checks not green)"
fi
behind=$(gh api "repos/{owner}/{repo}/compare/$base...$commit" --jq .behind_by)
if [[ "$behind" != 0 ]]; then
    fail "PR #$pr's branch $head lacks $behind commits of $base, so its checks didn't build what the merge makes: gh pr update-branch $pr"
fi
# A stacked PR would bring the PR below it in with it, past that one's own gate. Both PRs of a stack
# list the shared commits, so the older one (the lower number) counts as the one below. All of its
# commits are compared, not only its head, which moves when a fix is pushed.
commits=$(gh pr view "$pr" --json commits --jq '.commits[].oid')
others=$(gh pr list --base "$base" --state open --limit 100 --json number --jq '.[].number')
for other in $others; do
    if ((other >= number)); then
        continue
    fi
    other_commits=$(gh pr view "$other" --json commits --jq '.commits[].oid')
    if grep -qxFf <(echo "$other_commits") <<<"$commits"; then
        fail "PR #$pr contains commits of PR #$other, which is still open: merge #$other first"
    fi
done
# Exit status 0 only when every check passed (8: still pending).
if ! gh pr checks "$pr" >/dev/null; then
    fail "PR #$pr has checks that are failing or pending"
fi
body=$(gh pr view "$pr" --json body --jq .body)
for line in '**Real GPU:**' '**Spec check:**'; do
    if [[ "$body" != *"$line"* ]]; then
        fail "PR #$pr's body has no $line line (.claude/skills/implement/SKILL.md, section 5)"
    fi
done
labels=$(gh issue view "$issue" --json labels --jq '[.labels[].name] | join(" ")')
if [[ " $labels " == *" needs-design "* ]]; then
    fail "issue #$issue is labelled needs-design: it waits for the owner's decision"
fi

if [[ $failures -gt 0 ]]; then
    exit 1
fi
if [[ $check_only -eq 1 ]]; then
    echo "PR #$pr passes the gate at ${commit:0:8}."
    exit 0
fi

# Refuses when the branch moved since the checks above.
gh pr merge "$pr" --merge --match-head-commit "$commit"
gh issue close "$issue" --comment "Merged into \`$base\` by #$pr; reaches main with the milestone PR."

python=python3
if [[ "$(uname -s)" == MINGW* || "$(uname -s)" == MSYS* ]]; then
    python=python # python3 can be the Microsoft Store's stub
fi
if ! "$python" "$(dirname "${BASH_SOURCE[0]}")/tick-ledger.py" "$pr" "$issue"; then
    echo "warning: the merge is done, but the ledger isn't updated: tools/tick-ledger.py $pr $issue" >&2
fi
