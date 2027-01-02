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
  The label keeps two issues of one area from running in parallel into one branch (AGENTS.md) and puts
  neither first. Several milestones may be planned and run at once, on shared areas too: each builds
  without the other's changes, and the one that reaches main second resolves the conflicts.
- **Blocked-by relations are the only order.** An "A before B" inside a milestone and a wait for
  another milestone both exist as relations between issues ([which ones](#drafting-issues)):
  whatever picks the next issue, a script included, reads relations and not prose. A description's
  **Waits for:** line sums the waits up for the owner; where the two differ, the relations win.
- A milestone's description gives its target, a checkable "done when" (a result, not its list of
  issues) and what is out of scope. Its issues have full bodies; a milestone that waits for another
  one may keep outline bodies, each written out against the code
  ([Issues](#issues) with the outline's number) before work on it starts.
- **Every "done when" bullet names who checks it:** a command (a unit test, a device check, a
  reference image, an image the session looks at) or the owner. A bullet that needs the work of
  several issues together is asserted by the milestone's **closing issue**, which every other issue
  of the milestone blocks, directly or through others; a milestone whose bullets each belong to one
  issue has none. A result one issue delivers is that issue's bullet; where the target names it in
  the closing issue's sample (the sample's flash blooms), the closing issue's bullet asserts it
  there as well. The description is the one source of the assertions: the issue that adds a
  bullet's check quotes the bullet in its **Done when** and adds no wording of its own to it, so
  `/implement`'s spec check holds the check against the description's words.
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
   - `<command>`: <the result it asserts> (#<the issue that adds the check>, or "exists")
   - Owner: `<command>`: <what to do by hand, and what to see or hear>

   **Out of scope:** <the neighbouring work this leaves out>

   **Waits for:** <each awaited milestone and why; drop the line if none>
   ```

   "Done when" describes the result, never the list of issues. Sort each bullet by who can check it:
   what input fed through `Engine::headlessInput`, a value the check reads (a pixel's brightness, a
   sound's level), a count or a reference image can show is a command's; the owner gets what takes a
   hand on a device (a gamepad, a mouse), an ear, or a judgement of how it feels or looks in motion.
   A result with both parts becomes a bullet of each form, the Owner bullet holding only the part no
   command shows. Write the command bullets first, from the target. Each has its whole command as a
   session types it (`ctest --preset <preset> -R "<test>"` or `-L <module>`; `build/<preset>/...`
   with every argument for a run that is no test) and names one issue: a result whose checks several
   issues add is a bullet per issue. A check that does not exist yet has the name (the `aegis-test`
   flag, the test's name) that its issue's **Content** gives it. Until step 5 a bullet names its
   issue by the draft's title. What only CI shows (validation on lavapipe) is no bullet: every
   registered device test runs there.

   A reference image asserts only that a frame is the recorded one: "matches its reference" alone is
   a bullet only for a frame that must not change. A bullet that says what the frame shows (it
   blooms, the weapon is whole, nothing draws there) names what fails without it, the first of these
   that can tell: a value the check reads from the frame and what it is held against (a pixel beside
   the flash against the same pixel with the flash's intensity at 1, a pixel of the weapon where the
   wall would cut it against the wall's colour, a pixel where a light's disc was against a run
   without the light), or the session's look at an image, written as the command that writes the
   image and what it must show.

   An order sentence ("A first", "B after C") goes into a relation, shown in step 4's list;
   **Waits for:** only sums up the waits.
3. **Draft the issues** (see [Drafting issues](#drafting-issues)): full bodies, or outline bodies
   when the milestone waits for another one. A backlog issue that is part of the target moves
   in rather than being duplicated. Aim for five to ten. A target that needs more is two targets: plan
   the first, and propose the second as its own milestone.

   When a bullet spans issues, draft the closing issue last, in the form of #1050, #1060 and #1099
   ("Add a <name> sample and its check"): a sample scene that uses the milestone's parts together,
   and an `aegis-test --check <name>` scene check (`tests/device/checks/scene/`, labelled as `tests/README.md`
   says; one that needs a shell of its own is an `aegis-test --<name>` beside it) that drives it with scripted input and asserts each command bullet that spans issues. Its
   **Done when** quotes those bullets from the description. It is blocked by the milestone's other
   [leaves](#drafting-issues), so every other issue blocks it directly or through others. The owner
   bullets are what stays for the owner: they go word for word, without the "Owner:", into the
   closing issue's "Needs the owner" list (with no closing issue, into that of the issue that builds
   what the bullet shows), and from there into the milestone PR's **Try it**.
4. **Show and wait.** Present the milestone draft and a numbered list: for each issue its **title**,
   **blocked by** with the reason for each relation, what it delivers, the "done when" bullets whose
   check it adds, size and labels, and whether it
   is new or moved from the backlog. End the list with every wait and order sentence of the description
   that has no relation, and settle each: add its relation by the [three cases](#drafting-issues), name
   it as a wait the owner has to keep, or take a sentence that fits no case out of the description. This
   step is done only when none is left, every "done when" bullet of the milestone draft has "Owner" or
   a command whose check fails when the bullet's result is missing, every command an issue or
   "exists", and every full body's **Done when** quotes the bullets whose check it adds. Where
   relations carry only part of a wait, name the owner's part too. Ask
   whether "done when" is the right bar, whether the granularity is right and whether each blocker
   really gates its issue. Change the drafts until the owner approves them. Create nothing before that OK.
5. **Create** the milestone, then the issues and their relations ([commands](ISSUE-FORMAT.md#commands)),
   then write the issues' numbers into the description's "done when" bullets in place of the draft
   titles (the milestone PATCH command there).
   Done when every relation of the approved list is read back from GitHub, the description's
   **Waits for:** line names the ones that carry a wait, and every command bullet names its issue by
   number or says "exists".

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
calls for it and giving it the blockers [Drafting issues](#drafting-issues) asks for. The closing
issue's outline is written out as [Plan the target](#plan-the-target) step 3 drafts one: its form,
its quoted bullets and the owner bullets in "Needs the owner". A bullet of it that the code built
since cannot meet is a question for the owner (named in the body, with `needs-design`), never a
weaker assertion.

The edits to the target and to "done when" are shown to the owner and written only after their OK,
an edited bullet also into the **Done when** of each open issue that quotes it. A description whose
bullets predate the two forms of [Plan the target](#plan-the-target) step 2 keeps them until the
owner asks for the change. When the owner asks, rewrite the bullets by step 2, show them as in
step 4 with the issue each one names, and after the OK write the description and, in each full body
a bullet names, the **Done when** that quotes it and the **Content** its check needs. A result of
the old bullets that the target does not name (an issue's unit tests) moves into that issue's own
**Done when**, so "done when" does not become the list of issues.

Done when the outline has a full body and its relations are read back
([commands](ISSUE-FORMAT.md#commands)).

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
    by W's closing issue ([milestone rules](#milestone-rules)). When
    W has none, it is blocked by each of W's **leaves**, the issues that block no other issue of W.
    The roots that X blocks get these relations too, so they keep waiting for W if X closes early.
  - *One issue waits for one issue of another milestone:* that relation alone.

  A relation holds until its blocker closes, whichever PR merged, so a blocker that is already closed
  needs none. A leaf that W's PR into `main` left out keeps the issues it blocks waiting until it
  closes too. When `/start-milestone` runs W, it closes each issue on its merge into
  `milestone/<slug>`, before W's work is in `main`: a relation holds only until that merge, and the
  rest of the wait, until W's PR is in `main`, is the owner's to keep.

  An issue that joins a milestone after it was planned blocks that milestone's closing issue. Where
  the milestone has none and the new issue is a leaf, each waiting root of the milestones that wait
  for it is blocked by the new issue too.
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
