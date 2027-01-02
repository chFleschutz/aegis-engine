#!/usr/bin/env bash
# Waits until the session of one of these issues is done: its PR is open, or it stopped without one.
#
#   tools/wait-sessions.sh [--seconds <n>] <issue>...
#
#   <issue>         an issue whose session is working and has no open PR yet
#   --seconds <n>   how long to wait (default 480)
#
# Prints one line per issue whose session is done. Exit status:
#   0    at least one is done
#   124  all still working: run it again
#
# The app holds a session's report back until no other session of the coordinator works, so with two
# running, the first to finish would wait for the second (.claude/skills/start-milestone/SKILL.md).
# This asks GitHub instead: a PR counts once its body says `Closes #<issue>` and has the lines
# tools/merge-into-milestone.sh asks for; a stop is the needs-design label, or an unassignment in the
# last 15 minutes (an older one is from an earlier run of the issue).

set -euo pipefail

usage() {
    sed -n '2,11p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

limit=480
if [[ "${1:-}" == --seconds ]]; then
    [[ "${2:-}" =~ ^[0-9]+$ ]] || usage
    limit=$2
    shift 2
fi
[[ $# -gt 0 ]] || usage
for issue in "$@"; do
    [[ "$issue" =~ ^[0-9]+$ ]] || usage
done

# The open PRs that are complete, one per line: the PR's number, then the issues it closes.
complete_prs() {
    timeout 20 gh pr list --state open --limit 50 --json number,body --jq '
        .[] | select((.body | contains("**Spec check:**")) and (.body | contains("**Real GPU:**")))
        | "\(.number) \([.body | scan("Closes #([0-9]+)") | .[0]] | join(" ")) "'
}

# One line when the session of issue $1 stopped without a PR, nothing while it works.
stopped() {
    local issue=$1 labels last event time
    labels=$(timeout 15 gh issue view "$issue" --json labels --jq '[.labels[].name] | " \(join(" ")) "') || return 0
    if [[ "$labels" == *" needs-design "* ]]; then
        echo "#$issue: stopped with a question (needs-design)"
        return
    fi
    last=$(timeout 15 gh api --paginate "repos/{owner}/{repo}/issues/$issue/events?per_page=100" --jq '
        .[] | select(.event == "assigned" or .event == "unassigned")
        | "\(.event) \(.created_at | fromdateiso8601)"' | tail -n 1) || return 0
    read -r event time <<<"$last"
    if [[ "$event" == unassigned ]] && (($(date +%s) - time < 900)); then
        echo "#$issue: stopped and unassigned; the reason is its last comment"
    fi
}

# A failed or hung call is one missed poll. With two issues a poll takes 80 s at worst, so the last one
# still ends inside a Bash call's 10 minutes.
while true; do
    prs=$(complete_prs) || prs=
    found=0
    for issue in "$@"; do
        pr=$(grep -m1 " $issue " <<<"$prs" | cut -d ' ' -f 1) || true
        if [[ -n "$pr" ]]; then
            line="#$issue: PR #$pr is open"
        else
            line=$(stopped "$issue")
        fi
        if [[ -n "$line" ]]; then
            echo "$line"
            found=1
        fi
    done
    if [[ $found -eq 1 ]]; then
        exit 0
    fi
    if ((SECONDS + 30 > limit)); then
        echo "still working after ${SECONDS}s: $*"
        exit 124
    fi
    sleep 30
done
