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

**Try it**
- #<n>: `<command>`: <what to do, and what to see or hear>
```

`Closes #<n>` lines are left out: each issue is closed when it merges into the milestone branch.

## The chain

The app starts a session for you only on the **chain**: the turn the owner's message began, then
the turns your sessions' reports begin, one after another. A turn anything else begins (a wakeup, a
background command's notification, a PR monitor event, another session's message) is off the chain,
and so is every turn after it until the owner writes again. The run is unattended only while it
stays on the chain, so:

- **Wait in the foreground.** Every command runs in the foreground and ends by itself inside the
  10-minute command limit: `timeout 540 <command>`, run again while it exits 124. For a PR's checks:
  `timeout 540 gh pr checks <pr> --watch --interval 30`; when it ends at once after a push, it read
  the previous commit's checks (compare `gh pr view <pr> --json headRefOid`): run it again.
- **End the turn only to wait for a session of yours or for the owner:** a session's report
  continues you on the chain; a wakeup or a background command would continue you off it.
- **The milestone PR stays unwatched:** leave its Auto-fix off (`set_monitor`) and read its state
  with `gh`.

**Off the chain** the app refuses `start_session`. Propose the session as a card instead
(initiation `own_initiative`) and end the turn's message with "Start #<n>?"; the owner's click or
answer (then `start_session` with the card's `proposal_id`) starts it, and their message begins a
new chain.

**Notify the owner** with `PushNotification`, one line naming what they must do, for these four
and nothing else: a card to start, a parked issue, a pause, and the milestone PR ready.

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
(`gh api repos/{owner}/{repo}/issues/<n>/dependencies/blocked_by --jq '.[] | "\(.number) \(.state)"'`),
and it shares no `area/*` label with an
issue being worked in any milestone (open, assigned, no `needs-design`: `gh issue list --state open
--limit 300 --json number,assignees,labels`). Among several, take the one that unblocks the most.
None left: while a session of yours runs, or an issue waits only for an area another milestone is
working, wait (d); with no issue left open, go to step 3; otherwise **pause**, naming what holds each
open issue (parked, or blocked by #<n> of another milestone).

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

A refused start means you are off **the chain**: propose the card and notify the owner.

**Two at once:** with one session running, go back to a and start a second. Two is the cap
until a third is measured: each session builds its own worktree, and each build already uses all of
the PC's 12 threads.

**d. Wait.** While a session of yours runs, end the turn. When a report (or the owner) continues
you, look at every session you started (`list_sessions`, linked) and its PR (`gh pr list --state
open --search "<n>"`), not only the one that reported: the app can hold a report back. Carry on with
e for each that finished, then pick again (a). With no session running and an issue waiting only
for an area another milestone is working, wait for the area in the foreground (the chain): repeat
2a's area query in a `timeout 540 bash -c 'until <the area is free>; do sleep 120; done'`.

**e. Gate and merge.** Merge only when every point holds, each checked on GitHub, not taken from
the report:
- the PR's base is `milestone/<slug>` and it is not a draft (`gh pr view <pr> --json baseRefName,isDraft,mergeStateStatus`);
- its checks are green for its head commit (`gh pr checks <pr>`); while they are pending, wait in
  the foreground (the chain);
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
notify them, and pick again. Only issues that don't depend on a parked one go on. **Pause** when 2 issues
are parked or nothing unblocked is left.

**Pause** means: the turn's message and a notification say "M<n> paused: <why>", the ledger up to
date, and no new session until the owner answers; a session still running finishes and is gated as usual (d, e). The owner
answers in the issue (`/grill <n>` fills its **Decisions** and removes the label) and tells you to
go on; the issue is ready again.

## 3. Finish
When every issue is merged: sync main as in 2b, then start one last session (same brief form) with
`use_worktree: false`, so it works in your worktree, already on the milestone branch: run
`tools/session-start.sh` (submodules and configure), build, run the full `ctest -LE flaky` with
device tests, write the result into the ledger's **Real GPU** line, write the ledger's **Try it**
list, and report. **Try it** is copied from the merged PRs' **Try it** sections in merge order, each
entry under its issue's number and its command one that runs in a checkout of `milestone/<slug>`
(a PR without the section gets its entry from the issue's **Verification**); the session adds only
what the issues' work shows together. Then `gh pr ready <pr>` (the full CI with
the lavapipe shards runs now). `gh pr checks --watch` can exit 0 at once on the draft's old `CI
passed` while the new jobs are pending, so wait on the list instead, in the foreground (the chain):
`timeout 540 bash -c 'until out=$(gh pr checks <pr>); grep -q lavapipe <<<"$out" && ! grep -q
pending <<<"$out"; do sleep 60; done'`. A red check goes back to the last session (follow up with
it). Once its CI is green, notify the owner and end the turn's message with the **summary**:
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
