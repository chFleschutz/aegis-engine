---
name: start-milestone
description: Run a milestone unattended on a milestone branch, one session per issue, ending in one PR into main for the owner to review.
argument-hint: <milestone number or title>
disable-model-invocation: true
---

You are the **coordinator** of the milestone `$ARGUMENTS` names (a number like `43`, `M43`, or a title;
if none is given, ask which). Each issue is built by its own **issue session** and merged into the
**milestone branch** `milestone/<slug>`; the owner reviews only the **milestone PR** from that branch
into main. Run this from a desktop session in a new worktree (the app's worktree option): step 1
puts that worktree on the milestone branch, so the owner sees the milestone's state in your
session, can build and try it there, and the app removes the worktree once the milestone PR merges.

You hold no code: your worktree only follows the milestone branch (step 1). You read session reports, GitHub state and the **ledger**, and act on them:
diffs, builds and tests belong to the sessions. A session's report is its claim; GitHub is the
proof. The workflow's rules are in AGENTS.md ("Milestone branches"); this file is the sequence.

## The ledger

The milestone PR's body, opened as a draft after the first issue merges (GitHub refuses a PR with
no commits). It is the coordinator's memory: after a compaction or a restart, rebuild your state
from it and from GitHub, never from recall. Rewrite it with `gh pr edit <pr> --body-file <file>`
after every change:

```
<The milestone's target, one sentence, from its description.>

**Issues** (merge commits on this branch, in order)
- [x] #<n> <title> (#<pr>, <merge sha>)
- [ ] #<n> <title>: parked, <the question in one line>
- [ ] #<n> <title>

**Provisional decisions** (taken for the owner; confirm or change in review)
- #<n>: <decision>, <why>; undo: <where>

**Parked** (waiting for the owner)
- #<n>: <question>; options <a / b>; recommended <a>

**Follow-ups filed:** #<n>, #<n>

**Real GPU:** <the final session's full ctest: passed | not run, why>

**Try it** (checking the result by hand, from the final session)
- #<n>: <command>; <what to do, and what you should see>
```

`Closes #<n>` lines are left out: each issue is closed when it merges into the milestone branch.

## 1. Start or resume
- Find the milestone (`gh api repos/{owner}/{repo}/milestones --jq '.[] | "\(.number) \(.title)"'`)
  and its slug: `m<n>-<short-name>`, e.g. `milestone/m43-smooth-asset-loading`.
- **Resume** if `origin/milestone/<slug>` exists: read the ledger and the issues' states, and go on
  at the step they show. Other milestones may run beside this one: the owner decides how many.
- Otherwise create the branch from main without touching the main checkout's own branch:
  `git fetch origin && git push origin origin/main:refs/heads/milestone/<slug>`.
- Put your worktree on it: `tools/start-branch.sh milestone/<slug> origin/milestone/<slug>` (the
  branch then tracks origin's). Already on it (a resume in the same session), skip this. When it
  says another worktree has the branch checked out, that is an earlier coordinator's: tell the
  owner to archive that session.
- **Follow the branch:** after every merge into it (2e), run `git pull --ff-only &&
  tools/init-submodules.sh --quiet`, so your worktree always shows the milestone as it stands. The
  only commits you make in it are the merges of main (2b); never edit files there.
- Check the issues (`gh issue list --milestone "<title>" --state open --json number,title,labels,assignees,body`):
  an `Outline · size` body or a `needs-design` label is parked from the start. Done when every
  open issue is either ready or in the ledger's **Parked** list.

## 2. Each issue
**a. Pick.** The next issue is open, unassigned, not parked, and every issue blocking it is closed
(`gh api repos/{owner}/{repo}/issues/<n>/dependencies/blocked_by --jq '.[] | "\(.number) \(.state)"'`;
"Waits for" lines in the milestone or issue count too), and it shares no `area/*` label with an
issue being worked in any milestone (open, assigned, no `needs-design`: `gh issue list --state open
--limit 300 --json number,assignees,labels`). Among several, take the one that unblocks the most.
None left: while a session of yours runs, or an issue waits only for an area another milestone is
working, wait (d); otherwise go to step 3 if nothing is parked, else **pause**.

**b. Sync main.** If `origin/main` has commits the milestone branch lacks
(`git rev-list --count origin/milestone/<slug>..origin/main`), merge it in your worktree: `git fetch origin
&& git pull --ff-only && git merge --no-edit origin/main`, and on a clean merge `git push` and
`tools/init-submodules.sh --quiet`. On conflicts, `git merge --abort` and give it to a session (the
brief in c, with "merge origin/main into the milestone branch, resolve, build and run the full
`ctest -LE flaky`, push" as its task) before picking again.

**c. Start the issue session**: one fresh session per issue (fresh context, `use_worktree: true`:
its own app worktree, which `/implement` puts on the issue's branch from `origin/milestone/<slug>`,
and which the app removes when it archives the session), titled after the issue, with this brief:

> Run `/implement <n> auto --base milestone/<slug>`. You are one issue of milestone `<title>`,
> run unattended by a coordinator session; the owner reviews only the milestone PR. Read
> AGENTS.md ("Milestone branches") first. Notes from earlier issues: <carry-over, or "none">.
> End with a report: the PR number, its checks, the provisional decisions you took, issues you
> filed, and a note for later issues of this milestone if one needs it. If you stop without a
> PR, report the question exactly as you posted it on the issue.

**Who starts it:** the app starts a session only from the turn the owner's own message began (and
the session reports chained to it). On a turn a wakeup or a session's report began, propose the
session as a card instead (`start_session`, initiation `own_initiative`) and end the turn's message
with "Start #<n>?"; the owner's answer starts it with the card's `proposal_id`. Waiting on CI inside
the turn the owner began (`gh pr checks <pr> --watch`) keeps the next start in that turn.

**Two at once:** with one session running, go back to a and start a second. Two is the cap
until a third is measured: each session builds its own worktree, and each build already uses all of
the PC's 12 threads.

**d. Wait** for the next report of a running session, or for an area another milestone is working.
Meanwhile schedule a wakeup every 60 minutes as a **stall guard**: on waking, check each running
session's state and its PR (`gh pr list --state open --search "<n>"`); carry on with e for each that
finished with its report held back, then pick again (a); schedule the next wakeup while something is
still waited for.

**e. Gate and merge.** Merge only when every point holds, each checked on GitHub, not taken from
the report:
- the PR's base is `milestone/<slug>` and it is not a draft (`gh pr view <pr> --json baseRefName,isDraft,mergeStateStatus`);
- its checks are green for its head commit (`gh pr checks <pr>`);
- its branch contains the milestone branch's head (`gh api
  repos/{owner}/{repo}/compare/milestone/<slug>...<branch> --jq .behind_by` is 0), so its checks
  built what the merge produces. When another issue merged first or main was synced since, run `gh
  pr update-branch <pr>` and gate again once its checks rerun; a conflict goes back to the session;
- its body's **Notes** name the spec check's and `/code-review`'s findings as fixed or left with a
  reason (`tools/merge-into-milestone.sh` refuses a body without its **Real GPU:** and **Spec
  check:** lines);
- the issue has no `needs-design` label.

Then `tools/merge-into-milestone.sh <pr> <n>` (it merges with a merge commit and closes the issue),
follow the branch (1), archive the issue session (`archive_session`; the app does it itself on
the merge when the owner's "auto-archive after PR merge" setting is on, and archiving removes its
worktree; the SessionStart hook deletes the kept branch within a day), and update the ledger: tick the issue, copy
the PR's **Provisional** notes and filed issues. A point that fails goes back to the session (follow
up with it, not a new one); after 3 rounds, park the issue. Then pick again (a).

**f. Parked.** A session that stopped with an owner question (it labels the issue `needs-design`):
add the question to **Parked**, give the owner the question and its options in the turn's message,
and pick again. Only issues that don't depend on a parked one go on. **Pause** when 2 issues
are parked or nothing unblocked is left.

**Pause** means: the turn's message says "M<n> paused: <why>", the ledger up to date, and no new session
until the owner answers; a session still running finishes and is gated as usual (d, e). The owner
answers in the issue (`/grill <n>` fills its **Decisions** and removes the label) and tells you to
go on; the issue is ready again.

## 3. Finish
When every issue is merged: sync main as in 2b, then start one last session (same brief form) with
`use_worktree: false`, so it works in your worktree, already on the milestone branch: run
`tools/session-start.sh` (submodules and configure), build, run the full `ctest -LE flaky` with
device tests, write the result into the ledger's **Real GPU** line, write the ledger's **Try it**
list, and report. **Try it** has one entry per merged issue: for a
change a player or editor user sees, the commands to build and run it from a checkout of
`milestone/<slug>` (target, executable, `--scene`) and what to do and look for; for an internal
change, the test, reference image or doc that shows it. Then `gh pr ready <pr>` (the full CI with
the lavapipe shards runs now). `gh pr checks --watch` can exit 0 at once on the draft's old `CI
passed` while the new jobs are pending, so wait on the list instead, in the background:
`until out=$(gh pr checks <pr>); grep -q lavapipe <<<"$out" && ! grep -q pending <<<"$out"; do
sleep 60; done`. Once its CI is green, end the turn's message with the **summary**:
"M<n> ready for review: <PR link>", then one line per issue in merge order (its number, merge sha
and what changed, in plain words), the provisional decisions most worth confirming, and the **Try
it** entries as commands the owner can paste, each in its own code block. Done when the PR is
ready, its CI green, and the summary covers every merged issue.

**Review changes:** when the owner says the milestone PR has comments, start one session
(`use_worktree: false`, in your worktree) to address them with commits pushed straight onto
`milestone/<slug>`, rerunning the checks the change needs; tell the owner when it is pushed.

After the owner merges the milestone PR, say the milestone is done: GitHub deletes the merged
`milestone/<slug>` itself (the repository deletes head branches on merge), and archiving your
session, which the app does on the merge, removes your worktree.
