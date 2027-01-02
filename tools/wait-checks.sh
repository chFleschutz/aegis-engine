#!/usr/bin/env bash
# Waits for the CI of a PR's head commit and ends inside the 10 minutes an agent's Bash call gets
# unless it sets a longer `timeout`.
#
#   tools/wait-checks.sh [--after <run id>] [--seconds <n>] <pr>
#
#   --after <run id>  skip this run and older ones: `gh pr ready` starts a second run on the same
#                     commit, and until it exists the draft's green one is the newest
#   --seconds <n>     how long to wait (default 480)
#
# Prints one line, plus the failed jobs when red. Exit status:
#   0    green
#   1    red
#   124  still pending: run it again
#
# It follows the newest Build run of the head commit, not `gh pr checks`, which right after a push
# can still list the previous commit's results. The limit leaves two minutes spare, and every gh call
# is bounded: a command that overruns goes to the background, whose notification takes a milestone's
# coordinator off its chain (.claude/skills/start-milestone/SKILL.md).

set -euo pipefail

usage() {
    sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

after=0
limit=480
while [[ "${1:-}" == --* ]]; do
    [[ "${2:-}" =~ ^[0-9]+$ ]] || usage
    case $1 in
    --after) after=$2 ;;
    --seconds) limit=$2 ;;
    *) usage ;;
    esac
    shift 2
done
[[ $# -eq 1 ]] || usage
pr=$1

state="no answer from GitHub yet"
while true; do
    # A failed or hung call is one missed poll. The head is read again each time: a push moves it.
    if commit=$(timeout 20 gh pr view "$pr" --json headRefOid --jq .headRefOid) &&
        run=$(timeout 20 gh run list --workflow Build --commit "$commit" --event pull_request \
            --limit 10 --json databaseId,status,conclusion \
            --jq "[.[] | select(.databaseId > $after)] | max_by(.databaseId) // empty |
                \"\(.databaseId) \(.status) \(.conclusion)\""); then
        read -r id status conclusion <<<"$run" || true
        if [[ -z "$run" ]]; then
            state="no CI run at ${commit:0:8} yet"
        elif [[ "$status" != completed ]]; then
            state="run $id at ${commit:0:8} is $status"
        elif [[ "$conclusion" == success ]]; then
            echo "green: PR $pr at ${commit:0:8} (run $id)"
            exit 0
        else
            echo "red: PR $pr at ${commit:0:8}: $conclusion (run $id)"
            timeout 20 gh run view "$id" --json jobs --jq '.jobs[]
                | select(.conclusion != "success" and .conclusion != "skipped")
                | "  \(.name): \(.conclusion) \(.url)"' || true
            exit 1
        fi
    fi
    if ((SECONDS + 20 > limit)); then
        echo "pending after ${SECONDS}s: PR $pr, $state"
        exit 124
    fi
    sleep 20
done
