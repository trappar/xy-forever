# How the maintainer runs development with agents

This is the maintainer's own way of running XY Forever's development with coding agents. It is not a rule for
contributors or their agents: the repository's rules are in [AGENTS.md](../../AGENTS.md). The maintainer's
workspace guide points its main agent here for "continue development".

- [Two agents at once](two-agents.md): one worktree per agent and item, taking turns at the device
- [Status notes](status-template.md): the template for the main agent's local notes

## The orchestrator

The main agent, the **orchestrator**, works the GitHub issue queue one item at a time and keeps issues
current. With sub-agents, it never reads or edits source, tests or build scripts: it delegates every implementation
and every question about how the code works (the maintainer's "why does X happen?" too) and relays the answer.
It reads issues, PRs, CI logs, the issue list and the status notes. Its jobs: issues, briefs, confirming check
receipts (`mise run check --confirm`), pushing, device scripts, status notes, telling the maintainer what is
ready. Only a session with no sub-agents at all works items itself, in sequence. Read only what the task needs.

## One item

1. `gh issue list` (another agent works here too: [two agents](two-agents.md)); read
   your status notes (`<private>/xy-forever/status/README.md`). Setup unfinished: [ONBOARDING.md](../../ONBOARDING.md) first.
2. `uv run xyf-host --timeout 5 status`: ready `device` items go first when the device is connected.
   If the maintainer says it is absent, or there was no [first device install](../operating/first-install.md) yet,
   skip the check and device items.
3. Resume your own in-progress item (its worktree, branch or PR), else take the first open issue that is
   unassigned, not blocked (no open "blocked by" link, no `blocked` label) and not a `thread` or `decision`, in
   milestone order, then issue number. Waiting `decision` issues go to the maintainer.
4. Read `gh issue view <N>`. With sub-agents, a worker does the branch, commits and checks (4–6) from your brief.
   **Branch** from up-to-date `main` in its own worktree ([two agents](two-agents.md)).
5. Work in small commits; after each change, `mise run test-changed` ([checks](../operating/checks.md)).
6. Once per PR, `mise run check`. Then **PR**: push, `gh pr create`, body "Closes #<N>".
7. **CI green** (`gh pr checks <n> --watch`) is the merge check; fix failures in the branch (a worker's job, with
   sub-agents). A check never stands in for a device test.
8. Stop when a decision needs the maintainer, nothing is unblocked, or told to.

Progress lives on GitHub (branch, PR). Comment on unfinished items so the next session can resume.
Keep working on independent tasks while a question waits; a deferrable one becomes a `decision` issue.
GitHub text uses the maintainer's voice ("I", "my"). A sub-agent gets the issue, what to read, its
constraints and the report wanted.

## Changing the plan

Each issue stands alone and follows `.github/ISSUE_TEMPLATE/`: Summary, testable Acceptance criteria, linked
Notes; the milestone it plainly belongs to (none is fine for a loose end). Labels, only when they apply:
`device` (needs the OP-XY), `device:risky` (adds interrupt code, a new stock call or new reset behaviour),
`blocked` (reason in the last comment), `thread` (a loose end, not yet an item), `decision`. Dependencies use "blocked by" links:
`gh api -X POST repos/{owner}/{repo}/issues/<N>/dependencies/blocked_by -F issue_id=<needed issue id>`.
Findings made while working an item are fixed in its branch and listed in its PR body; a new issue only when
the fix would take over the PR. `thread` is for findings with no related open work. PR titles are plain.
Dropping requirements, changing the [shape](../goals/decisions.md#shape-and-stock-code), or relaxing safety rules needs the maintainer.
Prefer work that reaches a device test soonest: byte matches and simulation cannot prove a device loads a build.

## Where things go

| Thing | Place |
|---|---|
| What to do next, loose ends, questions for the maintainer | GitHub issues: items, `thread`, `decision` (`gh issue list`) |
| Device state, installed build, open device problems, session notes, approvals | your status notes: `<private>/xy-forever/status/README.md` (outside the repository; detail in leaf files beside it) |
| Research findings, decisions, rejected options, evidence and follow-ups | the relevant GitHub issue |
| Current facts developers need (addresses, formats, design, safety) | the reference doc or code comment that owns them |
| Logs, dumps, probe output, screenshots, scratch scripts | `../private/xy-forever/sessions/<date>-<topic>/`, never the repository |

Keep your status notes current whenever a build is installed or tested, or the device state changes.

## The device

- **One agent talks to the device at a time.** Any agent can take the [device lease](../operating/device-lease.md).
- **`device:risky` items run only with the maintainer present.**

Everything else about device work: [SAFETY.md](../SAFETY.md) (binding) and [OPERATING.md](../OPERATING.md).
