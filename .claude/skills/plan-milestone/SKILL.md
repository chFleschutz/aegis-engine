---
name: plan-milestone
description: Suggest the next targets, plan one as a milestone, or break a plan or an outline issue into full issues.
argument-hint: [target | issues <plan path, doc step or issue number>]
disable-model-invocation: true
allowed-tools: Bash(gh issue view *), Bash(gh issue list *), Bash(gh issue create *), Bash(gh issue edit *), Bash(gh label list*), Bash(gh api repos/*/milestones*), Bash(gh api repos/*/issues/*), Bash(gh api --method POST repos/*/issues/*/dependencies/blocked_by *), Read, Write, Grep, Glob
---

Plan milestones by the [milestone rules](#milestone-rules): any number open, with no
stages, worked by `/start-milestone`, as many at once as the owner starts. Pick the branch by
`$ARGUMENTS`:

| `$ARGUMENTS` | Branch |
| --- | --- |
| empty | [Suggest targets](#suggest-targets) |
| `issues <plan path, doc step or issue number>` | [Issues](#issues) |
| anything else, the target | [Plan the target](#plan-the-target) |

## Milestone rules

- Any number of milestones may be open. An open issue with no milestone is in the **backlog**; there
  is no backlog milestone. A milestone has no stage
  or slot: it is open until its "done when" is met. Titles are `M<n>: <name>`, each `n` one past the
  highest ever used; the numbers are IDs, not the working order.
- **Areas keep issues apart.** A milestone's areas are the `area/*` labels of its issues.
  Several milestones may be planned and run at once, on shared areas too: the label keeps two issues
  of one area from running in parallel (AGENTS.md) and puts neither first.
- **Blocked-by relations are the only order.** An "A before B" inside a milestone and a wait for
  another milestone both exist as relations between issues ([which ones](#drafting-issues)):
  whatever picks the next issue, a script included, reads relations and not prose. A description's
  **Waits for:** line sums the waits up for the owner; where the two differ, the relations win.
- A milestone's description gives its target, a checkable "done when" (a result, not its list of
  issues) and what is out of scope. Its issues have full bodies; a milestone that waits for another
  one may keep outline bodies, each written out against the code
  ([Issues](#issues) with the outline's number) before work on it starts.
- Once a milestone's first item has started, its scope is frozen: an issue joins it only if its
  "done when" can't be met without it (a bug the milestone's own work caused, a missing
  prerequisite). Anything else, a related follow-up or a new feature included, goes to another open
  milestone whose target it serves, or stays in the backlog. Backlog bugs may be worked at any time without
  joining a milestone.
- Once "done when" is met the milestone closes, even with issues left, which move to another open
  milestone or back to the backlog (`gh issue edit <n> --remove-milestone`).
- The decisions are ADRs in `docs/adr/`.

## 1. Gather context

Every branch starts here. Read the open milestones with their descriptions
(`gh api repos/{owner}/{repo}/milestones --jq '.[] | "\(.number) \(.title)\n\(.description)"'`), their
issues (`gh issue list --milestone "<title>" --json number,title,labels`) and the backlog
(`gh issue list --search "no:milestone" --limit 200 --json number,title,labels`). For a target or a plan, also read what it leans on:
the design docs and ADRs it cites, `GLOSSARY.md` for names, and enough of the code to know what
exists. Branches that draft issues read [`ISSUE-FORMAT.md`](ISSUE-FORMAT.md).

Done when you can say, for each piece of the subject, what exists today and what changes.

## Suggest targets

Collect candidate targets from clusters of backlog issues that
share an area or a chain of blockers, open `needs-design` issues, and what the open milestones unblock
once they close. Propose two to four. For each: the target in one line, the result its "done when"
would check, its areas and the open milestones that share them, why now (what it unblocks or fixes),
the backlog issues it would take in, and a size in issues. Recommend one, preferring areas no open
milestone holds.

Done when every backlog cluster of three or more issues appears,
as a proposal or in one "passed over" line with its reason. When the owner picks one, continue with
[Plan the target](#plan-the-target).

## Plan the target

1. **Check the areas and the waits.** Name the areas its issues will carry and the open milestones that
   share them, then the open milestones it waits for: those whose changes its issues build on. A shared
   area alone is no wait. With no wait it can start once created; with one, its issues may stay outlines.
2. **Draft the milestone.** Title `M<n>: <name>`, numbered by the [milestone rules](#milestone-rules). Description:

   ```md
   **Target:** <the outcome, in a sentence>

   **Done when:**
   - <a result someone can check: a scene that renders, an editor flow, a test or reference image>

   **Out of scope:** <the neighbouring work this leaves out>

   **Waits for:** <each awaited milestone and why; drop the line if none>
   ```

   "Done when" describes the result, never the list of issues. An order sentence ("A first", "B after
   C") goes into a relation, shown in step 4's list; **Waits for:** only sums up the waits.
3. **Draft the issues** (see [Drafting issues](#drafting-issues)): full bodies, or outline bodies
   when the milestone waits for another one. A backlog issue that is part of the target moves
   in rather than being duplicated. Aim for five to ten. A target that needs more is two targets: plan
   the first, and propose the second as its own milestone.
4. **Show and wait.** Present the milestone draft and a numbered list: for each issue its **title**,
   **blocked by** with the reason for each relation, what it delivers, size and labels, and whether it
   is new or moved from the backlog. End the list with every wait and order sentence of the description
   that has no relation, and settle each by the [three cases](#drafting-issues): add its relation, name
   it as a wait the owner has to keep, or take a sentence that fits no case out of the description. This
   step is done only when none is left. Where relations carry only part of a wait, name the owner's part too. Ask
   whether "done when" is the right bar, whether the granularity is right and whether each blocker
   really gates its issue. Change the drafts until the owner approves them. Create nothing before that OK.
5. **Create** the milestone, then the issues and their relations ([commands](ISSUE-FORMAT.md#commands)).
   Done when every relation of the approved list is read back from GitHub and the description's
   **Waits for:** line names the ones that carry a wait.

## Issues

Break the plan path, doc step or issue number after `issues` into full issues, without a new milestone.
Draft them ([Drafting issues](#drafting-issues), full bodies), then show and wait as in
[Plan the target](#plan-the-target) step 4, and create them. Each takes the open milestone whose
target it serves when the plan is that milestone's work (if that milestone has started, only when its
"done when" can't be met without the issue; say why when you show it), and no milestone (the backlog) otherwise. Leave
the source issue as it is.

An **outline issue** is the exception: re-check its milestone's target and "done when" against the
current code and what has merged since it was planned, draft any edits to them, and rewrite the
outline in place with its full body (`gh issue edit`), splitting, merging or dropping it where the code
calls for it and giving it the blockers [Drafting issues](#drafting-issues) asks for. Done when it has a
full body and its relations are read back ([commands](ISSUE-FORMAT.md#commands)).

## Drafting issues

Each issue is one PR, verifiable on its own and small enough for one session. Write each body to a file
in the scratchpad.

- **Prefactoring first:** make the change easy, then make the easy change.
- **Blockers** only where one issue genuinely gates another; an issue with none can start at once. A
  **root** is an issue that no issue of its milestone blocks, "X first" relations not counted: an issue
  held only by "X first" is still a root. Each order is one of three cases:
  - *Inside the milestone:* "A, then B" is B blocked by A. "X first" is every other root blocked by X.
    A sequence that only takes turns in one area is no order: the area label does that.
  - *The milestone, or some of its issues, waits for milestone W:* each waiting root (every root, when
    the whole milestone waits; a waiting issue whose own blockers don't wait counts as one) is blocked
    by W's **closing issue**, the one every other issue of W blocks, directly or through others. When
    W has none, it is blocked by each of W's **leaves**, the issues that block no other issue of W.
    The roots that X blocks get these relations too, so they keep waiting for W if X closes early.
  - *One issue waits for one issue of another milestone:* that relation alone.

  A relation holds until its blocker closes, whichever PR merged, so a blocker that is already closed
  needs none. A leaf that W's PR into `main` left out keeps the issues it blocks waiting until it
  closes too. When `/start-milestone` runs W, it closes each issue on its merge into
  `milestone/<slug>`, before W's work is in `main`: a relation holds only until that merge, and the
  rest of the wait, until W's PR is in `main`, is the owner's to keep.
- **Existing issues:** a piece an open issue already covers stays in that issue, which you list in the
  breakdown and leave unedited unless this branch moves it into the milestone. It can still block a new one.
- **Open decisions:** one only the owner can make stays open: name it in the body and label the issue
  `needs-design`. Where the plan is merely unclear, pick a reading and put it to the owner when you show
  the breakdown.
- **A wide mechanical change** can't land green as one slice of the work, so sequence it: add the new
  form beside the old, migrate the callers in batches (per module or folder), each its own issue blocked
  by the add, then delete the old form in an issue blocked by every batch.

Before showing the drafts, two passes over them:

1. **Fact-check.** Dispatch a subagent with the drafts to mark every claim about the code (a name, a
   field, a signature, "X exists", "nothing does Y") TRUE, FALSE or PARTLY, with `file:line`. It marks
   two more things the same way: each "The session runs" command (TRUE when its executable, flag,
   preset, scene and test label exist today, or the **Content** of the issue or of one that blocks it
   adds them) and each **Done when** item (TRUE when it can name the default check or the line that
   shows it). Correct the drafts by its report. Done when every claim, command and item is marked and
   none is FALSE or PARTLY.
2. **Scenarios.** Run each **Content** bullet through the concrete cases it will meet: play mode, a
   multi-selection, a different parent or world, an empty or huge input, a second instance. Each "how"
   one raises goes into **Decisions** with a pick, or stays open under `needs-design`. Done when every
   bullet has met its cases.
