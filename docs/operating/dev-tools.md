# Development tools

Part of [Operating the device](../OPERATING.md). Setting a workspace up: [ONBOARDING.md](../../ONBOARDING.md).

## Tools

- **Pinned:** mise installs Python, uv, Node, pnpm, gh and lefthook (`mise.toml`; checksums in `mise.lock`).
  `mise tasks` lists the commands; `mise run TASK --help` shows a task's arguments. In a shell without
  `mise activate`, prefix commands with `mise exec --`.
- **Python** runs via `uv run` (`uv.lock`; a uv workspace: the repository's `xyf_dev` and the published `xy_forever`,
  `clients/python/`, are installed in `.venv`, no `sys.path` edits): the tools as `uv run xyf-host`,
  `uv run xyf-build`, `uv run xyf-package`, `uv run xyf` (each with `--help`), scripts as `uv run scripts/AREA/NAME.py`,
  modules as `uv run -m xyf_dev.NAME` (`xyf_dev.build.NAME`, `xyf_dev.host.NAME` for those folders).
- **JS:** pnpm, one workspace (`web/`, `clients/ts`; `pnpm-lock.yaml`). The packages use TypeScript 7; lint is
  oxlint and format oxfmt (`.oxlintrc.json`, `.oxfmtrc.json`; Prettier-compatible output).
- **TypeScript work** (`web/`, `clients/ts`): after each change `mise run web-test-changed` (the Vitest tests
  your changes affect); `mise run test-changed` runs those too, beside the Python and C++ ones. `mise run
  web-test` runs them all, `mise run web-e2e` the browser tests.
- **Lint and format:** `mise run lint`, `mise run format`; the pre-commit hook (`lefthook.yml`) runs them on
  staged files.
- **Checks:** [checks.md](checks.md); CI: [ci.md](ci.md).

## Folders outside the checkout

- **Private folder:** `../private/` (layout: `xyf_dev/paths.py`): firmware, keys, decompiled listings,
  build outputs, device reports, sessions, your status notes. Firmware may also go to the checkout's
  gitignored `build/`. Elsewhere: `uv run scripts/dev/setup.py init --private DIR` (recorded in `xyf.local.json`),
  or `XYF_PRIVATE` for one shell.
- A worktree finds it, and `xyf.local.json`, through the main checkout (`main_checkout` in `xyf_dev/paths.py`).

## A fresh worktree

Put extra worktrees outside the workspace folder (the one holding this checkout and `private/`), for example in
`../<workspace>-worktrees/`: an editor opened on the workspace watches every checkout inside it (VS Code's Vitest
extension starts a watcher for each). A worktree's `.venv` and `node_modules` are its own: `mise run setup` there
before checks. `mise run check` runs in several worktrees side by side: pruning (`scripts/dev/clean.py`) skips build
folders touched in the last hour and keeps each worktree's newest verified build, and receipts are keyed by tree
(`--confirm` works from any worktree).

Shared across the worktrees of one clone, keyed on content (hashes, never paths or timestamps), so a new worktree
starts from what the others hold:

- **Firmware:** Turborepo's cache is the main checkout's `.turbo/cache` (`TURBO_CACHE_DIR`, set by
  `scripts/dev/firmware_cache.py`): a worktree at the same build sources restores `build/product` instead of building it.
- **Dependencies:** pnpm's content-addressed store and uv's cache are the machine's, shared by default.
- **testmon:** `mise run test-changed` seeds a worktree's `.testmondata` from the newest sibling's
  (`scripts/dev/seed_testmon.py`); what differs by content reruns, so another commit's data is sound.
  C++ that the sibling never tested runs everything once.
- **Host C++:** `uv sync` builds `build/hosttest` per tree (about 10 s).

## Docker

Every firmware build, and every test that runs the Blackfin toolchain, runs in one pinned Linux image
(`xyf_dev/build/container.py`), so a tree gives the same `os.ldr` on every OS and in CI. The host keeps the firmware
cache: a cached `mise run build` never starts the container.

- **What each OS needs:** macOS: Docker Desktop. Linux: Docker Engine, your user in the `docker` group (the
  container runs as you, so what it writes is yours). Windows: Docker Desktop with the WSL2 backend; clone, run
  mise and every command inside a WSL2 distribution (a checkout on the Windows drive is slow through the mount).
- **The image:** `docker/toolchain.Dockerfile` builds Open-XY's toolchain from its pinned source (their
  `tools/gcc/build-linux.sh`) plus the Python and uv of `mise.toml` (change them together). `toolchain-image.yml`
  publishes it to `ghcr.io/trappar/xy-forever-toolchain` for linux/amd64 and linux/arm64, each checked against its
  tool hashes (a pull request that changes it publishes one named after its head commit; a registry layer cache,
  `:buildcache-amd64`/`-arm64`, keeps a small Dockerfile change quick); `pins/toolchains.json` pins its digest ("image"). `mise run setup` pulls it; by hand: `uv run -m
  xyf_dev.build.container pull`, or any command in it: `uv run -m xyf_dev.build.container run xyf-build --xyf-crash-trigger
  --out build/crash`.
- **A toolchain change:** publish the new image (a pull request that changes the Dockerfile publishes it, named
  after its head commit), then pin its digest and tool hashes. The usual checks and device tests verify it.

## Open-XY upstream

Open-XY facts come from upstream: `../private/xy-forever/open-xy-upstream/`, made by `setup.py fixtures`
(fetch it first when a question needs current upstream), naming the commit used. A workspace `../open-xy` is a
fork: it shows what that fork does, never what upstream does. If someone cites an open-xy fact upstream does
not show, ask where they saw it (a branch, a pull request, the
website).

## Commands that are not mise tasks

```sh
uv run xyf-host status                      # the device over USB (--sim 127.0.0.1:7341,7342: the simulator)
uv run -m xyf_dev.host.census REPORT.bin      # decode a census file an older build wrote
uv run scripts/dev/setup.py import-stock --from-device   # the stock pair off the OP-XY (first device install)
```
