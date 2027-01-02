# ADR Format

ADRs live in `docs/adr/`, one file per decision, numbered in sequence: `0001-slug.md`,
`0002-slug.md`. The slug says what was decided (`0007-engine-hosts-the-game.md`). `tools/adr-numbers.sh --next`
prints the number to take: it also counts the ADRs of milestones that haven't reached main.

## Template

```md
# {The decision, as a statement}

Decided {date}, see [`docs/{doc}.md`](../{doc}.md).

{What was decided.} Why: {the trade-off}. → {the issues it drives, as links}.
```

An ADR can be a single paragraph: the value is in recording *that* a decision was made and *why*.
Drop the "see" clause when no design doc holds the details. Write links out in full; reference-style
links break when text moves.

## Optional sections

Only include these when they add genuine value. Most ADRs won't need them.

- **Considered options**: only when the rejected alternatives are worth remembering
- **Consequences**: only when non-obvious downstream effects need to be called out

## Status

An accepted ADR has no status line. When a later ADR replaces one, the old one gets
`` Superseded by [`NNNN-slug.md`](NNNN-slug.md). `` under its title, and its row in the index says so.

## Landing it

Add a row to the index, `docs/adr/README.md`. An ADR may land in the feature PR that makes the
decision; when parallel PRs pick the same number, the one that merges later renumbers. Cite it by its
file name (AGENTS.md "Decisions are ADRs"). With no PR (a grilling session on a `needs-design`
issue), open a docs-only PR with it.
