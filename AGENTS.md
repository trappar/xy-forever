# XY Forever: agent guide

XY Forever is a firmware manager for the OP-XY, with sound packs; never a bootloader. It is a chain-loaded
second-stage `os.ldr`: the real 1.2.1 bootloader (never modified) loads it from the
NAND boot partition, and it boots firmware files from `/yaffs2/xy-forever/`.

## Before you start

- **Setup:** if `mise run doctor` exits non-zero, setup is unfinished: follow [ONBOARDING.md](ONBOARDING.md) first.
- **Safety:** read [docs/SAFETY.md](docs/SAFETY.md) (**binding**: never brick an OP-XY) before anything that
  reaches the firmware or the device. Device work starts with the
  [first device install](docs/operating/first-install.md) when it has not happened yet.
- **Work** is tracked in [GitHub issues](https://github.com/trappar/xy-forever/issues) and lands through pull
  requests.

**Context is the cost.** Read only what the task needs: an index before its leaves, and the part of a long
file or output that answers the question. An agent doc over its byte budget (`tests/test_docs_budget.py`) is
split into a tree, never squeezed.

| Task | Read |
|---|---|
| Tools, commands, private folder, worktrees, the build image, Open-XY upstream | [docs/operating/dev-tools.md](docs/operating/dev-tools.md) |
| Tests, tiers, budgets, the PR gate | [checks](docs/operating/checks.md) |
| Hardware session, install, reports, the device lease, working at the device | [docs/OPERATING.md](docs/OPERATING.md) |
| Design, boot flows, where code lives | [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) |
| Stock addresses, keys, display, yaffs, `.tfw`, RE tools | [docs/HARDWARE.md](docs/HARDWARE.md) |
| On-device files and formats | [docs/STORAGE.md](docs/STORAGE.md) |
| Product scope and decisions | [docs/GOALS.md](docs/GOALS.md) |
| Safety constraints, device lessons, host access | [docs/SAFETY.md](docs/SAFETY.md) |
| What owners and firmware developers read | [README.md](README.md), `docs/guide/`, `docs/develop/` |
| How the maintainer runs development with agents (the maintainer's own process, not rules for you) | [docs/maintain/workflow.md](docs/maintain/workflow.md) |

## Rules for this repository

- **Private data stays out of git:** firmware and other teenage engineering bytes, keys, decompiled listings,
  build outputs and device reports live in the private folder ([dev tools](docs/operating/dev-tools.md)). Never print or commit key material.
- **Tools:** mise, uv and pnpm pin everything; Python runs via `uv run`; `mise tasks` lists the commands.
- **Open-XY facts come from upstream**, never from a workspace fork, and name the commit used
  ([dev tools](docs/operating/dev-tools.md#open-xy-upstream)).
- **Checks:** after each change, `mise run test-changed`; once per PR, `mise run check` on a committed tree (lint, the
  build, every tier but the sweeps); CI is the merge check. None stands in for a device test ([checks](docs/operating/checks.md)).
- **The device:** `docs/SAFETY.md` rules every device action. One host session at a time holds the OP-XY
  ([device lease](docs/operating/device-lease.md)).
- **Git:** one branch and one pull request per change, from up-to-date `main`; extra worktrees go outside the
  workspace folder ([dev tools](docs/operating/dev-tools.md#a-fresh-worktree)). Never push to `main`. No AI
  attribution in commits or PRs.
- **Human docs** (`README.md`, `docs/guide/`, `docs/develop/`) describe only what ships, in plain words, and change
  with any behaviour they describe; internals belong in the reference (the rest of `docs/`).
- **Current facts belong in their owning reference or code comment.** Research findings, decisions and
  follow-ups belong in GitHub issues; use Git history for derivation. Logs and scratch files never go in the
  repository.
