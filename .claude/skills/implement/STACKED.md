# A stacked issue (`--stack <branch>`)

Your issue builds on, or shares an area with, the **lower PR**: the PR of `<branch>`, whose checks
were still running when the coordinator started you. That PR's open issue is no reason to stop.
Follow [`SKILL.md`](SKILL.md) with these changes:

- **Set up:** ask for the lower PR's state first (`gh pr view <lower pr> --json state --jq .state`).
  - `OPEN`: `tools/start-branch.sh <branch of the issue> origin/<branch>`.
  - `MERGED`: go on as without `--stack`; GitHub deleted the branch on the merge.
- **`<base>`** of `tools/check-commits.sh`, the spec check and `/code-review` is `origin/<branch>` while
  the lower PR is open and `origin/milestone/<slug>` once it has merged. Ask for its state before each.
- **Before the first push:** `git fetch origin && git merge --no-edit origin/milestone/<slug>`, then
  `tools/init-submodules.sh --quiet`. When `git diff --stat ORIG_HEAD HEAD` is empty (only the lower
  PR's merge commit came in) or there was nothing to merge, push; otherwise rebuild and run section
  4's checks again first.
- **Your PR's base** is `milestone/<slug>` from the start, also while the lower PR is open: CI picks its
  scope by the base branch. The PR shows the lower PR's commits until that one has merged.

## When the lower PR is parked

The coordinator tells you. Move your own commits onto a new branch; the old one stays as it is, so
nothing is rebased or force-pushed:

```
git fetch origin
old=$(git branch --show-current)
own=$(git rev-list --reverse --no-merges HEAD --not origin/<branch> origin/milestone/<slug>)
git switch --no-track -c "$old-alone" origin/milestone/<slug>
git cherry-pick $own
tools/init-submodules.sh --quiet
```

Then build and run section 4's checks again, push the new branch, open the PR from it, close the old
PR if you had opened one (`gh pr close <old pr> --comment "Continues in #<new pr>"`), and report.
