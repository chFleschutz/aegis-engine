#!/usr/bin/env bash
# Refuses Bash tool commands whose heredocs the Bash tool mangles (the PreToolUse hook in
# .claude/settings.json runs it before every Bash call). Two cases, both seen on Windows:
#
#   - A command of more than 80 lines with a heredoc can fail as a whole with "unexpected EOF while
#     looking for matching `''", although bash parses it fine. 29 commands in the last 80 sessions
#     failed so; every one had 99 lines or more.
#   - "\\" in a quoted heredoc (<<'EOF') arrives as "\", so the written file differs from the
#     command with no error.
#
# The hook gets the command unmangled, so it saves each heredoc's content to a file and the agent runs
# its command again with `< <file>` in place of the heredoc, instead of writing the content twice. Only
# the content is saved: the command itself stays in the call, where the permission rules and
# tools/check-commit.sh read it. An unquoted heredoc that expands something ($, ` or \) can't be read
# from a file as it is; the agent is told to write that one with the Write tool.
# Exit 2 refuses the call and passes stderr to the agent; exit 0 lets it run.
#
#   tools/check-heredoc.sh < <hook JSON>
#
# Reads the hook's JSON input on stdin and only looks at tool_input.command. No jq on Git Bash, so
# awk decodes the JSON string, byte by byte (LC_ALL=C), so that the saved text is exact.

set -euo pipefail

# Where the contents go, as the agent's tools name it (C:/... on Windows).
folder=${TMPDIR:-/tmp}
if command -v cygpath >/dev/null; then
    folder=$(cygpath -m "$folder")
fi

LC_ALL=C awk -v max_lines=80 -v prefix="${folder%/}/heredoc-$$-$RANDOM" '
# The value of n hexadecimal digits of s from i on.
function hex(s, i, n,    value, k) {
    value = 0
    for (k = 0; k < n; k++) value = value * 16 + index("0123456789abcdef", tolower(substr(s, i + k, 1))) - 1
    return value
}

# The UTF-8 bytes of a code point.
function utf8(code) {
    if (code < 128) return sprintf("%c", code)
    if (code < 2048) return sprintf("%c%c", 192 + int(code / 64), 128 + code % 64)
    if (code < 65536)
        return sprintf("%c%c%c", 224 + int(code / 4096), 128 + int(code / 64) % 64, 128 + code % 64)
    return sprintf("%c%c%c%c", 240 + int(code / 262144), 128 + int(code / 4096) % 64, \
        128 + int(code / 64) % 64, 128 + code % 64)
}

# Decodes the JSON string that starts after the opening quote at s[i].
function json_string(s, i,    out, c, e, code) {
    out = ""
    for (; i <= length(s); i++) {
        c = substr(s, i, 1)
        if (c == "\"") break
        if (c != "\\") { out = out c; continue }
        e = substr(s, ++i, 1)
        if (e == "n") out = out "\n"
        else if (e == "t") out = out "\t"
        else if (e == "r") out = out "\r"
        else if (e == "b") out = out "\b"
        else if (e == "f") out = out "\f"
        else if (e == "u") {
            code = hex(s, i + 1, 4); i += 4
            if (code >= 55296 && code < 56320 && substr(s, i + 1, 2) == "\\u") {  # a surrogate pair
                code = 65536 + (code - 55296) * 1024 + hex(s, i + 3, 4) - 56320; i += 6
            }
            out = out utf8(code)
        }
        else out = out e  # \" \\ \/
    }
    return out
}

{ input = input $0 "\n" }

END {
    if (!match(input, /"command"[ \t\r\n]*:[ \t\r\n]*"/)) exit 0
    command = json_string(input, RSTART + RLENGTH)
    n = split(command, lines, "\n")

    heredocs = 0; head = 1; tail = 0; backslash_line = 0
    for (l = 1; l <= n; l++) {
        line = lines[l]
        if (head <= tail) {  # inside the body of the oldest open heredoc
            end = line
            if (strip[head]) sub(/^\t+/, "", end)
            if (end == delim[head]) { head++; continue }
            if (quoted[head] && !backslash_line && index(line, "\\\\")) backslash_line = l
            if (!quoted[head] && line ~ /[$`\\]/) expands[head] = 1
            body[head] = body[head] end "\n"
            continue
        }
        # Openers on this line: <<WORD, <<-WORD, << "WORD", <<\WORD; not the here-string <<<.
        rest = line
        while (match(rest, /<<-?[ \t]*(\\|\047|")?[A-Za-z_][A-Za-z0-9_]*/)) {
            token = substr(rest, RSTART, RLENGTH)
            before = RSTART > 1 ? substr(rest, RSTART - 1, 1) : ""
            rest = substr(rest, RSTART + RLENGTH)
            if (before == "<") continue
            tail++; heredocs++
            strip[tail] = token ~ /^<<-/
            opener[tail] = l
            sub(/^<<-?[ \t]*/, "", token)
            quoted[tail] = token ~ /^(\\|\047|")/
            sub(/^(\\|\047|")/, "", token)
            delim[tail] = token
        }
    }

    if (heredocs && n > max_lines)
        reason = sprintf("This command has a heredoc and %d lines. The Bash tool can fail on a heredoc command over %d lines with \"unexpected EOF while looking for matching quote\", although bash parses it.", n, max_lines)
    else if (backslash_line)
        reason = sprintf("Line %d has a double backslash inside a quoted heredoc. The Bash tool delivers it as a single backslash, so the content would differ from what you wrote, with no error.", backslash_line)
    else
        exit 0

    print reason > "/dev/stderr"
    print "Nothing ran. Run the command again with each heredoc replaced as follows, without writing its content again:" > "/dev/stderr"
    for (h = 1; h <= heredocs; h++) {
        if (h >= head) {
            printf "  line %d, <<%s: no end line found; if it is a heredoc, write its content with the Write tool, else put the command in a script\n", opener[h], delim[h] > "/dev/stderr"
            continue
        }
        if (expands[h]) {
            printf "  line %d, <<%s: unquoted and expands $, ` or \\, so write the expanded content with the Write tool\n", opener[h], delim[h] > "/dev/stderr"
            continue
        }
        file = prefix "-" h ".txt"
        printf "%s", body[h] > file
        close(file)
        printf "  line %d, <<%s: < \"%s\"\n", opener[h], delim[h], file > "/dev/stderr"
    }
    exit 2
}
'
