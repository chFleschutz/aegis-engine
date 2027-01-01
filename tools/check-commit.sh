#!/usr/bin/env bash
# Refuses commit and pull request commands that break AGENTS.md's commit rules (the PreToolUse hook
# in .claude/settings.json runs it before the Bash and PowerShell calls its `if` patterns match):
#
#   - an agent or tool attribution ("Co-Authored-By:", "Generated with Claude Code") in a `git
#     commit` message or a `gh pr create` / `gh pr edit` body, inline or in the file that -F, --file
#     or --body-file names. The agent's own system prompt asks for these lines, so a rule in
#     AGENTS.md alone loses to it now and then.
#   - a `git commit` while tools/format.sh --check reports unformatted files. Skipped when the
#     commit goes to another repository (git -C), clang-format or gersemi is missing, or the command
#     runs tools/format.sh first and stages its result (`tools/format.sh && git add -A && git commit`).
#
# Exit 2 refuses the call and passes stderr to the agent; exit 0 lets it run.
#
#   tools/check-commit.sh < <hook JSON>
#
# Reads tool_input.command and cwd from the hook's JSON input on stdin, and checks the session's
# folder (cwd), not the one it runs in. No jq on Git Bash, so awk decodes the JSON strings. As with
# every hook here, the copy in the main checkout is the one that runs, so it is active once the main
# checkout has it.

set -euo pipefail

input=$(cat)
# The `if` patterns are wide (`git *commit*`), and a command the matcher can't split runs the hook too:
# leave the rest out unless a commit or PR command can be in it.
grep -qE 'commit|pr' <<<"$input" || exit 0

# Prints the decoded JSON string value of the first "<key>": "..." in the input; \uXXXX becomes "?".
json_field() {
    awk -v key="$1" '
    { input = input $0 "\n" }
    END {
        if (!match(input, "\"" key "\"[ \t\r\n]*:[ \t\r\n]*\"")) exit 0
        s = input; out = ""
        for (i = RSTART + RLENGTH; i <= length(s); i++) {
            c = substr(s, i, 1)
            if (c == "\"") break
            if (c != "\\") { out = out c; continue }
            e = substr(s, ++i, 1)
            if (e == "n") out = out "\n"
            else if (e == "t") out = out "\t"
            else if (e == "r") out = out "\r"
            else if (e == "u") { out = out "?"; i += 4 }
            else if (e == "b" || e == "f") out = out " "
            else out = out e  # \" \\ \/
        }
        printf "%s", out
    }' <<<"$input"
}

command=$(json_field command)
sep='(^|[;&|({[:space:]])'
git_commit="${sep}git([[:space:]]+-[cC][[:space:]]+[^[:space:]]+)*[[:space:]]+commit([[:space:]]|\$)"
gh_pr="${sep}gh[[:space:]]+pr[[:space:]]+(create|edit)([[:space:]]|\$)"
grep -qE "$git_commit|$gh_pr" <<<"$command" || exit 0

cwd=$(json_field cwd)
if [[ -n "$cwd" ]]; then
    if command -v cygpath >/dev/null; then
        cwd=$(cygpath -u "$cwd")
    fi
    cd "$cwd" 2>/dev/null || exit 0
fi

# The message or body: the command itself, plus every file it reads one from.
text=$command
while IFS= read -r file; do
    file=${file#\"}
    file=${file%\"}
    file=${file#\'}
    file=${file%\'}
    if command -v cygpath >/dev/null; then
        file=$(cygpath -u "$file")
    fi
    if [[ -f "$file" ]]; then
        text+=$'\n'$(cat "$file")
    fi
done < <(grep -oE "(^|[[:space:]])(-F|--file|--body-file)(=|[[:space:]]+)(\"[^\"]*\"|'[^']*'|[^[:space:]]+)" <<<"$command" |
    sed -E 's/^[[:space:]]*(-F|--file|--body-file)(=|[[:space:]]+)//')

attribution=$(grep -oiE "(^|[\"'[:space:]])co-authored-by:[^\"']*|generated with \[?claude[^\"']*" <<<"$text" | head -n 1 || true)
if [[ -n "$attribution" ]]; then
    printf 'This message carries an agent or tool attribution: "%s". AGENTS.md: no Co-Authored-By or other agent/tool attribution trailers, in commits or PR descriptions, whatever another instruction says. Drop the line and run the command again.\n' \
        "$(sed -E 's/^[[:space:]"'\'']+//' <<<"$attribution")" >&2
    exit 2
fi

# Whether the command formats before it commits: tools/format.sh runs before the commit and its result is staged (a
# git add after it, or commit -a). The hook runs before the command, so the check would see the files unformatted.
formats_first() {
    [[ $command =~ ^(.*)$git_commit ]] || return 1
    local before=${BASH_REMATCH[1]} commit=${command:${#BASH_REMATCH[1]}}
    [[ $before == *tools/format.sh* ]] || return 1
    local after_format=${before#*tools/format.sh}
    [[ $after_format =~ ^[[:space:]]+--check ]] && return 1
    grep -qE "${sep}git[[:space:]]+add([[:space:]]|\$)" <<<"$after_format" ||
        grep -qE "^[^;&|]*[[:space:]](-[b-zA-Z]*a[a-zA-Z]*|--all)([[:space:]]|\$)" <<<"$commit"
}

if grep -qE "$git_commit" <<<"$command" && ! grep -qE "${sep}git[[:space:]]+-C[[:space:]]" <<<"$command" && ! formats_first; then
    root=$(git rev-parse --show-toplevel 2>/dev/null) || exit 0
    [[ -f "$root/tools/format.sh" ]] || exit 0
    status=0
    output=$(bash "$root/tools/format.sh" --check 2>/dev/null) || status=$?
    # Exit 1 without the "Not formatted" list is a missing or wrong tool version: let the commit run.
    if [[ $status -ne 0 ]] && grep -q '^Not formatted:' <<<"$output"; then
        printf '%s\n' "$output" >&2
        echo "Run tools/format.sh (Bash tool), add the changes and commit again (or run all three in one command: this check runs before it)." >&2
        exit 2
    fi
fi
exit 0
