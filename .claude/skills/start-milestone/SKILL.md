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
from it and from GitHub, never from recall. `tools/merge-into-milestone.sh` ticks each issue and copies
its PR's provisional decisions; make every other change with `gh pr edit <pr> --body-file <file>`, from
the body as it stands on GitHub:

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
  10 minutes a Bash call gets by default, with room for what else its call does (one that overruns
  goes to the background): `tools/wait-checks.sh <pr>` for a PR's checks, `tools/wait-sessions.sh
  <n>...` for the issues' sessions (d), `timeout 480 <command>` for anything else, each run again
  while it exits 124.
- **End the turn only to wait for the last working session or for the owner:** a session's report
  continues you on the chain; a wakeup or a background command would continue you off it.
- **The owner answers here:** the app holds back the report of a turn the owner typed into an issue
  session, and the run stands still until they write to you. So when you give the owner a session's
  question, ask them to answer in this session, and pass the answer on with `SendMessage`, quoting
  their words. If they answered in the issue session anyway, ask for a "go on" here once it is done.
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
  an `Outline · size` body or a `needs-design` label is parked from the start.
- Match the milestone's "done when" to the issues: each bullet a command can check needs one issue
  whose **Done when** asserts all of it, a bullet that takes several issues' work included. Where none
  does, the brief of the issue that completes the bullet last asks for the missing check. Done when
  every open issue is ready or in the ledger's **Parked** list, and every such bullet has its issue.

## 2. Each issue
**a. Pick.** The next issue is open, unassigned, not parked, and every issue blocking it is closed
(`gh api repos/{owner}/{repo}/issues/<n>/dependencies/blocked_by --jq '.[] | "\(.number) \(.state)"'`),
and it shares no `area/*` label with an
issue of this milestone being worked (open, assigned, no `needs-design`: `gh issue list --milestone
"<title>" --state open --limit 100 --json number,assignees,labels`). Another
milestone's work in the area holds nothing back: it lands on its own branch, so waiting for it brings
none of it here. Among several, take the one that unblocks the most.

An issue of this run is **in CI** while its PR is open and waits only for its checks (its session
has reported or `tools/wait-sessions.sh` named the PR, and nothing is back with it to fix). The issues it
blocks and those of its area may start all the same, **stacked** on its PR (c), except:
- **Two PRs in CI** hold the issue back: it waits until one has merged, since a branch has one base.
- **The PR in CI is itself stacked** on one that hasn't merged: it waits for that merge, so a stack is
  never higher than two.

None left: while a session of yours runs or an issue is in CI, wait (d); with no issue left open, go to
step 3; otherwise **pause**, naming what holds each open issue (parked, or blocked by #<n>
of another milestone).

**b. Sync main,** unless an issue of the run is in CI: the merge would put its PR behind and start
its checks again, so put it off until none is. If `origin/main` has commits the milestone branch lacks
(`git rev-list --count origin/milestone/<slug>..origin/main`), merge it in your worktree: `git fetch origin
&& git pull --ff-only && git merge --no-edit origin/main`, and on a clean merge `git push` and
`tools/init-submodules.sh --quiet`. On conflicts, `git merge --abort` and give it to a session (the
brief in c, with "merge origin/main into the milestone branch, resolve, build and run the full
`ctest -LE flaky`, push" as its task) before picking again. Then read this file again if the merge
changed it (`git diff --stat ORIG_HEAD HEAD -- .claude/skills AGENTS.md`), and go on by the new text.

**c. Start the issue session**: one fresh session per issue (fresh context, `use_worktree: true`:
its own app worktree, which `/implement` puts on the issue's branch from `origin/milestone/<slug>` or,
stacked, from the lower PR's branch, and which the app removes when it archives the session), titled
after the issue and on the newest Opus model, whatever model you run on (`model`; so is every other
session you start), with this brief:

> Read `.claude/skills/implement/SKILL.md` and follow it with the arguments `<n> auto --base
> milestone/<slug>` (the Skill tool runs it only for the owner). You are one issue of milestone
> `<title>`, run unattended by a coordinator session; the owner reviews only the milestone PR. Read
> AGENTS.md ("Milestone branches") first. Notes from earlier issues: <carry-over, or "none">.
> End with a report as soon as the PR is open and complete, while its checks still run: the PR
> number, the provisional decisions you took, issues you filed, and a note for later issues of this
> milestone if one needs it. If you stop without a PR, report the question exactly as you posted it on
> the issue. The last message of your turn is the report, and ending the turn delivers it: never use
> `SendMessage` to reach the coordinator, since the app then stops it from starting sessions.

**Stacked** (a), the arguments are `<n> auto --base milestone/<slug> --stack <branch>`, and the
brief adds: "You start from `<branch>`, the branch of PR #<pr>, which waits for CI."

A refused start means you are off **the chain**: propose the card and notify the owner.

**Two at once:** with one session running, go back to a and start a second. An issue in CI doesn't
count: its session is idle until something goes back to it. Two is the cap until a third is measured:
each session builds its own worktree, and each build already uses all of the PC's 12 threads.

**d. Wait.** With no PR in CI left to wait for:
- **Two sessions running:** `tools/wait-sessions.sh <n>...` with the issues that have no open PR yet. The
  app holds back the first report until no session works; the script returns as soon as one of them has
  opened its PR or stopped. What its report would say stands in the PR's **Notes** or in the issue's last
  comment.
- **Otherwise** (one session running, or two that each fix a PR they already opened): end the turn;
  their report continues you.

When the script, a report or the owner continues you, look at every session you started
(`list_sessions`, linked) and its PR (`gh pr list --state open --search "<n>"`), not only the one that
is done. Then, in that same turn:
1. **Start first:** pick the next issue (a) and start its session (c), before any wait. The report
   put you on the chain, and the new session works while you wait.
2. **Then wait for the PRs in CI,** the lower one of a stack first: `tools/wait-checks.sh <pr>`,
   again while it exits 124, then e, red or green. When the lower one goes back to its session, leave
   the stacked one until it has merged: the session's report comes only after this turn ends.
3. Pick again (a): each merge frees issues.

**e. Gate and merge.** Merge only when both hold, checked on GitHub, not taken from the report:
- `tools/merge-into-milestone.sh --check <pr> <n>` passes; it names each point that fails. Pending
  checks: wait in the foreground (the chain). A stacked PR whose lower PR is open: merge that one
  first. Behind, because another issue merged first or main was synced since: run
  `gh pr update-branch <pr>` and gate again once its checks rerun; a conflict goes back to the session;
- the PR body's **Notes** name the spec check's and `/code-review`'s findings as fixed or left with a
  reason.

Then `tools/merge-into-milestone.sh <pr> <n>` (it merges with a merge commit, closes the issue and ticks
it in the ledger; for the first issue, open the milestone PR after the merge and run
`tools/tick-ledger.py <pr> <n>`), follow the branch (1), archive the issue session (`archive_session`; the app does it itself on
the merge when the owner's "auto-archive after PR merge" setting is on, and archiving removes its
worktree; the SessionStart hook deletes the kept branch within a day), and add the issues the
PR's **Notes** filed to the ledger's **Follow-ups filed**. A point that fails goes back to the session (follow
up with it, not a new one), which is running again until it reports; after 3 rounds, park the issue.
Then pick again (a).

**f. Parked.** A session that stopped with an owner question (it labels the issue `needs-design`):
add the question to **Parked**, give the owner the question and its options in the turn's message,
notify them, and pick again. Only issues that don't depend on a parked one go on. An issue already
stacked on the parked one's PR: when the two only share an area, tell its session that the lower PR is
parked, and it moves its commits off that PR's; when the parked issue blocks it, park it too.
**Pause** when 2 issues are parked or nothing unblocked is left.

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
what the issues' work shows together. Then mark the PR ready, which starts the full CI with the
lavapipe shards as a second run beside the draft's green one, and print the draft's run id:

```
gh run list --workflow Build --branch milestone/<slug> --limit 1 --json databaseId --jq '.[0].databaseId'; gh pr ready <pr>
```

Wait for the new run in the foreground (the chain): `tools/wait-checks.sh --after <that id> <pr>`,
again while it exits 124. A red job goes back to the last session (follow up with it). Once its CI
is green, notify the owner and end the turn's message with the **summary**: "M<n> ready for review:
<PR link>", then one line per issue in merge order (its number, merge sha and what changed, in plain
words), the provisional decisions most worth confirming, and the **Try it** entries as commands the
owner can paste, each in its own code block. Done when the PR is ready, its CI green, and the
summary covers every merged issue.

**Review changes:** when the owner says the milestone PR has comments, start one session
(`use_worktree: false`, in your worktree) to address them with commits pushed straight onto
`milestone/<slug>`, rerunning the checks the change needs; tell the owner when it is pushed.

After the owner merges the milestone PR, say the milestone is done: GitHub deletes the merged
`milestone/<slug>` itself (the repository deletes head branches on merge), and archiving your
session, which the app does on the merge, removes your worktree.
