# CI

Part of [Operating the device](../OPERATING.md), beside [checks](checks.md): what GitHub Actions runs, and when.

CI runs on Linux, without stock files or any other private file (the tests that need them skip). Its toolchain
tests run in the build image. `.github/workflows/ci.yml` runs on every pull request and on every push to `main`
except docs-only pushes. A newer push cancels a pull request's run in progress.

- **What changed** reads `.github/filters.yml` (one list of paths per job) and decides which jobs run.
- **Lint, web app, client, Python suite** runs on every pull request.
  - Lint runs always.
  - The doc budgets and the leak scan run when only docs changed. Otherwise the suite covers them.
  - The web, client and npm package checks and the web build run when `web` changed.
  - The Python suite (`mise run test-all`) runs when anything but docs changed.
  - On `main` it runs the Python suite only. That checks the merged result, and fills the mise and ccache caches.
    Only `main` saves those caches, so a pull request restores `main`'s and never evicts them.
  - The host C++ build goes through ccache, so a run recompiles only what changed.
- **Web app in Chrome** (`mise run web-e2e`) runs when `web` changed. The rig's own hang bound runs when the rig
  changed.
- **Firmware and site** runs when `site` changed (the firmware's inputs or the site's). It does three things:
  - It builds the product `os.ldr` once, in the build image, together with the mods check. That is the same bytes
    as any contributor's build of that tree.
  - It builds the site with that image staged as the preview and smoke-tests it with `wrangler pages dev`.
  - For a pull request from this repository, it deploys a Cloudflare Pages preview and comments its address.
- **Python package** builds `xyf` and checks it on Linux and Windows when `pypi` changed ([pypi.md](pypi.md)).
- **CI passed** waits for all of them. It fails when any job failed or was cancelled; a skipped job was not
  needed. It is the one check a merge requires, so a merge never waits on a path list.

Other workflows:

- `pages.yml` deploys the site from `main` ([web/docs/release.md](../../web/docs/release.md)).
- `pypi.yml` publishes `xyf`.
- `npm.yml` publishes the TypeScript client.
- `toolchain-image.yml` builds the build image ([dev tools](dev-tools.md#docker)).

The publish and deploy jobs run in the `pypi`, `npm` and `production` environments, which limit the refs they run
for. Every action is pinned to a full commit SHA, and Dependabot proposes updates weekly.
