---
name: grill
description: Interview the owner on a plan or a needs-design issue until every decision is settled.
disable-model-invocation: true
---

The subject is `$ARGUMENTS`: an issue number (read it with
`gh issue view <n> --json title,body,comments`, and the ADRs it cites in
`docs/adr/`), or else the plan in this conversation.

Call the Skill tool twice, for "grilling" and "domain-modeling".

For an issue, write the result back once the owner confirms the shared understanding: rewrite its
body in the [full format](../plan-milestone/ISSUE-FORMAT.md#full-body), with **Content** and
**Decisions** carrying what was settled, show it, and after the owner's OK run
`gh issue edit <n> --body-file <file>`. With no decision left open, also run
`gh issue edit <n> --remove-label needs-design`. Done when `/implement <n> auto` could take the
issue without asking anything.
