---
name: grill
description: Interview the owner on a plan, an issue or a milestone until every decision is settled.
disable-model-invocation: true
---

The subject is `$ARGUMENTS`:
- an issue number: read it with `gh issue view <n> --json title,body,comments`, and the ADRs it cites
  in `docs/adr/`;
- a milestone (`M<n>`): read its description
  (`gh api repos/{owner}/{repo}/milestones --jq '.[] | select(.title|startswith("M<n>:"))'`) and its
  open issues (`gh issue list --milestone "<title>"`, then each body as above); the design tree spans
  all of them, including the order and blockers between them;
- else the plan in this conversation.

Call the Skill tool twice, for "grilling" and "domain-modeling".

Before the first round, check every claim the issues make about the code (names, fields, signatures,
"X exists") with a subagent that marks each TRUE, FALSE or PARTLY with `file:line`; a false claim is a
correction to the body or a decision to put to the owner.

For an issue, write the result back once the owner confirms the shared understanding: rewrite its
body in the [full format](../plan-milestone/ISSUE-FORMAT.md#full-body), with **Content** and
**Decisions** carrying what was settled, show it, and after the owner's OK run
`gh issue edit <n> --body-file <file>`. With no decision left open, also run
`gh issue edit <n> --remove-label needs-design`. For a milestone, do this for each issue the session
changed, and add the blockers it settled as relations
([commands](../plan-milestone/ISSUE-FORMAT.md#commands)). Done when `/implement <n> auto` could take
each issue without asking anything.
