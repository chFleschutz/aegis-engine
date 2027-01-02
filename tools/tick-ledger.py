#!/usr/bin/env python3
"""Records a merged issue PR in the ledger, the body of its milestone's PR into main.

Ticks the issue's line, with the PR and its merge commit, and moves it below the issues ticked before
it, so the list keeps the merge order; then copies the PR's `- **Provisional:** ...` notes to the
ledger's provisional decisions. A second run changes nothing. tools/merge-into-milestone.sh runs it
after each merge; run it by hand for the first issue, whose merge comes before the milestone PR.

Usage: tools/tick-ledger.py [--dry-run] <pr> <issue>
       --dry-run prints the new ledger and leaves the milestone PR as it is
"""

import argparse
import json
import re
import subprocess
import sys


def gh(*args: str, stdin: str | None = None) -> str:
    # Bytes, because text mode would write CRLF on Windows.
    result = subprocess.run(["gh", *args], input=None if stdin is None else stdin.encode(),
                            stdout=subprocess.PIPE, check=True)
    return result.stdout.decode()


def provisional_notes(body: str) -> list[str]:
    """The PR's provisional decisions, each on one line."""
    notes: list[str] = []
    open_note = False
    for line in body.splitlines():
        if match := re.match(r"\s*- \*\*Provisional:\*\*\s*(.+)", line):
            notes.append(match[1].strip())
            open_note = True
        elif open_note and re.match(r"\s+[^\s-]", line):
            notes[-1] += " " + line.strip()
        else:
            open_note = False
    return notes


def section(lines: list[str], heading: str) -> tuple[int, int]:
    """The lines after the one that starts with `heading`, up to the next heading, blank lines left out."""
    start = next((i for i, line in enumerate(lines) if line.startswith(heading)), None)
    if start is None:
        raise ValueError(f"the ledger has no {heading} section")
    end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith("**")), len(lines))
    while end > start + 1 and not lines[end - 1].strip():
        end -= 1
    return start + 1, end


def tick(ledger: str, issue: int, title: str, pr: int, sha: str, notes: list[str]) -> str:
    lines = ledger.splitlines()

    start, end = section(lines, "**Issues**")
    old = next((i for i in range(start, end) if re.match(rf"- \[[ x]\] #{issue}\b", lines[i])), None)
    if old is None:
        raise ValueError(f"the ledger's issues have no line for #{issue}")
    if lines[old].startswith("- [ ]"):
        del lines[old]
        last = max((i for i in range(start, end - 1) if lines[i].startswith("- [x]")), default=start - 1)
        lines.insert(last + 1, f"- [x] #{issue} {title} (#{pr}, {sha})")

    start, end = section(lines, "**Provisional decisions**")
    kept = [line for line in lines[start:end] if line.strip() and line.strip() != "- none"]
    added = [line for note in notes if (line := f"- #{issue}: {note}") not in kept]
    lines[start:end] = (kept + added) or ["- none"]
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("pr", type=int)
    parser.add_argument("issue", type=int)
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", newline="\n")

    pr = json.loads(gh("pr", "view", str(args.pr), "--json", "state,baseRefName,mergeCommit,body"))
    base = pr["baseRefName"]
    if pr["state"] != "MERGED" or not base.startswith("milestone/"):
        print(f"error: PR #{args.pr} is {pr['state']} into {base}, not merged into a milestone/* branch", file=sys.stderr)
        return 1
    found = json.loads(gh("pr", "list", "--head", base, "--base", "main", "--state", "open", "--json", "number,body"))
    if not found:
        print(f"error: {base} has no open PR into main: open it with the ledger, then run this again", file=sys.stderr)
        return 1
    title = json.loads(gh("issue", "view", str(args.issue), "--json", "title"))["title"]

    old = found[0]["body"].replace("\r\n", "\n")
    try:
        new = tick(old, args.issue, title, args.pr, pr["mergeCommit"]["oid"][:8], provisional_notes(pr["body"]))
    except ValueError as error:
        print(f"error: PR #{found[0]['number']}: {error}", file=sys.stderr)
        return 1
    if args.dry_run:
        print(new, end="")
    elif new.strip() != old.strip():
        gh("pr", "edit", str(found[0]["number"]), "--body-file", "-", stdin=new)
        print(f"Ledger (PR #{found[0]['number']}): ticked #{args.issue}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
