# Issue format and creation

How [`plan-milestone`](SKILL.md) writes and creates issues: the body format, the labels and the
`gh` commands.

## Full body

The title is one imperative line. The body:

```md
Branch `<kind>/<slug>` · size <S|M|L>

**Design:** <the doc section, ADRs (by file name) and finding IDs it follows; drop the line if there are none>

**Problem:** <what is wrong today, with where and how much>

**Content:**
- <what to build, far enough that no "how" is left open>

**Decisions:**
- <each "how" settled, with what was picked; drop the section if Content leaves none>

**Out of scope:** <the neighbouring work this leaves out>

**Hazards:** <what the implementer must know before starting; drop the line if there are none. A claim about a third-party library's behaviour cites its vendored source under `external/`, checked there>

**Done when:** <conditions a session can show>

**Verification:**
The session runs:
- `<command>`: <the observation that passes: an exit code, a line of output, what its screenshot shows>

Needs the owner:
- `<command>`: <what to do by hand, and what to see or hear>
```

- **Problem** for a bug: what happens, what should happen instead, and the smallest reproduction (an
  `aegis-test` flag, an `Examples` scene, a test). For a feature: the gap it fills, as a fact about
  today's code. A claim about missing tests is checked against the tests that import the module
  (`git grep -l "import aegis.<module>;" tests/`): they may sit under another module's folder. A set
  of call sites is named by the command that lists it, never by a count, which goes stale.
- **Decisions** answer upfront what `/implement`'s design checkpoint would otherwise ask, so an
  unattended run can take the issue: the file layout, where data comes from, new defines or options,
  precedence rules, anything copied or generated at build time, and any other "how" that shapes a
  public API, a file format or a doc. One the owner hasn't made stays open: name it here as open and
  label the issue `needs-design`.
- **Hazards** for a repro or test that can hang the GPU (it freezes the machine, so it runs only with the
  owner's OK, as in [`diagnose`](../diagnose/SKILL.md); write "OK to run" when the owner gave it), a
  public API it breaks (naming it here approves the break).
- **Done when** holds only conditions that the default checks or a "The session runs" line can show.
  A condition that is a bullet of the milestone's "done when" is that bullet, quoted whole up to the
  issue it names ([milestone rules](SKILL.md#milestone-rules)); the issue's own conditions follow in
  its own words.
  The default checks are AGENTS.md's "Verify each commit" and, for what the diff itself shows (a doc
  that says something), `/implement`'s spec check. What only the owner can check stands under "Needs
  the owner": a list for the review, never a condition of the PR. A check that must pass before the
  merge is rewritten until a session can run it, or the issue gets `needs-design`.
- **Verification** names only what AGENTS.md's "Verify each commit" doesn't already require of every
  PR (building clean, `ctest -LE device`, the full `ctest`), sorted by who can run it:
  - **The session runs** what ends by itself and passes or fails by something it can read: an exit
    code, output, a screenshot it looks at, a timing. A windowed run that ends by itself
    (`aegis-test --frames 600`, `tools/capture-window.ps1`) belongs here and gives the issue
    `needs-gpu`.
  - **Needs the owner** holds what takes a hand on a device, an ear, or a judgement of how it feels
    or looks in motion.

  A check with both parts becomes a line in each list. Each line reads on its own: the whole command,
  the setup it needs (a file to write first, a gamepad), and what passes. Drop a list with nothing in
  it; with both empty, write `**Verification:** defaults`.

## Outline body

An issue of a milestone that waits for another one may be an outline until it is written out
([`issues <n>`](SKILL.md#issues)) before work on it starts:

```md
Outline · size <S|M|L>

<what it delivers, in one or two lines>

The full body is written before work on it starts.
```

## Labels

- the kind, matching the branch prefix: `fix/` is `bug`, `feat/` is `feature`, `test/` is `tests`,
  `docs/` is `documentation`, and the rest (`refactor`, `cleanup`, `style`, `build`, `ci`) share their name;
- `size/S`, `size/M` or `size/L`, as the labels define them (`gh label list --search size`);
- `area/*` when the issue sits in one area, from `gh label list`; two issues of one area don't run in
  parallel into one branch;
- `needs-gpu` when a check the session runs needs a real GPU (the reference images, a windowed run or Windows
  input, which CI's lavapipe job doesn't cover and cloud sessions can't run);
- `needs-design` for an open decision only the owner can make;
- `idea` for an unplanned nice-to-have, which stays in the backlog (no milestone).

## Commands

Create issues in dependency order, blockers first, so the relations can name real issues:

    gh issue create --title "<title>" --label <label> --label <label> --milestone "<milestone>" --body-file <file>

Drop `--milestone` for a backlog issue. Rewrite an existing issue (an outline written out, a backlog issue taken into a milestone):

    gh issue edit <n> --milestone "<milestone>" --body-file <file>

Add each blocker as a native relation, by its database id rather than its number:

    gh api repos/{owner}/{repo}/issues/<blocker> --jq .id
    gh api --method POST repos/{owner}/{repo}/issues/<n>/dependencies/blocked_by -F issue_id=<id>

Once all are added, read every issue's relations back with
`gh api repos/{owner}/{repo}/issues/<n>/dependencies/blocked_by --jq '.[].number'` and compare them with
the list the owner approved: add a missing one, and report one the list doesn't have.

Create or update a milestone, with its description in a file:

    gh api --method POST repos/{owner}/{repo}/milestones -f title="<title>" -F description=@<file>
    gh api --method PATCH repos/{owner}/{repo}/milestones/<number> -F description=@<file>

After the read-back, when the milestone waits for another, rewrite the description's **Waits for:** line
with the issue numbers: each awaited milestone, why, and the relations that carry the wait
(`M60: #1092 and #1093 are blocked by #1107, #1108, ...`).

Leave issues unassigned, since the assignee means started. Report the URLs of what you created.
