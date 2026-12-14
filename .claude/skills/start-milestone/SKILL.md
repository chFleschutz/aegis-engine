---
name: start-milestone
description: Run a milestone unattended on a milestone branch, one session per issue, ending in one PR into main for the owner to review.
argument-hint: <milestone number or title>
disable-model-invocation: true
---

You are the **coordinator** of the milestone `$ARGUMENTS` names (a number like `43`, `M43`, or a title;
if none is given, ask which). Each issue is built by its own **issue session** and merged into the
**milestone branch** `milestone/<slug>`; the owner reviews only the **milestone PR** from that branch
into main. Run this from a desktop session in the main checkout.

You hold no code. You read session reports, GitHub state and the **ledger**, and act on them:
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
```

`Closes #<n>` lines are left out: each issue is closed when it merges into the milestone branch.

## 1. Start or resume
- Find the milestone (`gh api repos/{owner}/{repo}/milestones --jq '.[] | "\(.number) \(.title)"'`)
  and its slug: `m<n>-<short-name>`, e.g. `milestone/m43-smooth-asset-loading`.
- **Resume** if `origin/milestone/<slug>` exists: read the ledger and the issues' states, and go on
  at the step they show. Stop if another `milestone/*` branch is in flight
  (`git ls-remote --heads origin 'milestone/*'`): one milestone at a time.
- Otherwise create the branch from main without touching the main checkout's own branch:
  `git fetch origin && git push origin origin/main:refs/heads/milestone/<slug>`.
- Check the issues (`gh issue list --milestone "<title>" --state open --json number,title,labels,assignees,body`):
  an `Outline · size` body or a `needs-design` label is parked from the start. Done when every
  open issue is either ready or in the ledger's **Parked** list.

## 2. Each issue
**a. Pick.** The next issue is open, unassigned, not parked, and every issue blocking it is closed
(`gh api repos/{owner}/{repo}/issues/<n>/dependencies/blocked_by --jq '.[] | "\(.number) \(.state)"'`;
"Waits for" lines in the milestone or issue count too). Among several, take the one that unblocks
the most. None left: go to step 3 if nothing is parked, else **pause**.

**b. Sync main.** If `origin/main` has commits the milestone branch lacks
(`git rev-list --count origin/milestone/<slug>..origin/main`), merge it in a scratch worktree:
`git worktree add --detach <scratch>/sync origin/milestone/<slug>`, `git -C <scratch>/sync merge
origin/main`, and on a clean merge `git -C <scratch>/sync push origin HEAD:milestone/<slug>`; then
`git worktree remove <scratch>/sync`. On conflicts, abort the merge and give it to a session (the
brief in c, with "merge origin/main into the milestone branch, resolve, build and run the full
`ctest -LE flaky`, push" as its task) before picking again.

**c. Start the issue session**: one fresh session per issue (fresh context, no worktree of its own:
`/implement` makes one), titled after the issue, with this brief:

> Run `/implement <n> auto --base milestone/<slug>`. You are one issue of milestone `<title>`,
> run unattended by a coordinator session; the owner reviews only the milestone PR. Read
> AGENTS.md ("Milestone branches") first. Notes from earlier issues: <carry-over, or "none">.
> End with a report: the PR number, its checks, the provisional decisions you took, issues you
> filed, and a note for later issues of this milestone if one needs it. If you stop without a
> PR, report the question exactly as you posted it on the issue.

Device tests need the GPU one run at a time: one issue session runs at a time.

**d. Wait** for the session's report. While it runs, schedule a wakeup every 60 minutes as a
**stall guard**: on waking, check the session's state and its PR (`gh pr list --state open --search
"<n>"`); if the session finished and its report was held back, carry on with e; otherwise schedule
the next wakeup.

**e. Gate and merge.** Merge only when every point holds, each checked on GitHub, not taken from
the report:
- the PR's base is `milestone/<slug>` and it is not a draft (`gh pr view <pr> --json baseRefName,isDraft,mergeStateStatus`);
- its checks are green for its head commit (`gh pr checks <pr>`);
- its body has the **Real GPU** line and its **Notes** name the spec check's and `/code-review`'s
  findings as fixed or left with a reason;
- the issue has no `needs-design` label.

Then `tools/merge-into-milestone.sh <pr> <n>` (it merges with a merge commit and closes the issue),
`tools/remove-worktree.sh <branch> --delete-branch`, and update the ledger: tick the issue, copy
the PR's **Provisional** notes and filed issues. A point that fails goes back to the session (follow
up with it, not a new one); after 3 rounds, park the issue.

**f. Parked.** A session that stopped with an owner question (it labels the issue `needs-design`):
add the question to **Parked**, send the owner a push notification with the question and its
options, and pick again. Only issues that don't depend on a parked one go on. **Pause** when 2 issues
are parked or nothing unblocked is left.

**Pause** means: notification ("M<n> paused: <why>"), the ledger up to date, and no new session
until the owner answers. The owner answers in the issue (`/grill <n>` fills its **Decisions** and
removes the label) and tells you to go on; the issue is ready again.

## 3. Finish
When every issue is merged: start one last session (same brief form) to sync main as in 2b, build,
run the full `ctest -LE flaky` with device tests, write the result into the ledger's **Real GPU**
line, and report. Then `gh pr ready <pr>` (the full CI with the lavapipe shards runs now), and send
the notification "M<n> ready for review: <PR link>". Done when the PR is ready and its CI green.

**Review changes:** when the owner says the milestone PR has comments, start one session to
address them with commits pushed straight onto `milestone/<slug>`, rerunning the checks the change
needs; tell the owner when it is pushed.

After the owner merges the milestone PR, delete the branch
(`git push origin --delete milestone/<slug>`) and say the milestone is done.
