# CI

Part of [Operating the device](../OPERATING.md), beside [checks](checks.md): what GitHub Actions runs, and when.

CI runs on Linux, without stock files or any other private file (the tests that need them skip). Its toolchain
tests run in the build image. `.github/workflows/ci.yml` runs on every pull request and on every push to `main`
except docs-only pushes. A newer push cancels a pull request's run in progress.

- **What changed** reads `.github/filters.yml` (one list of paths per job) on pull requests. A manual run
  selects all paths. Pushes to `main` skip this job and go straight to the Python suite.
- **Lint, web app and client** runs alongside the Python suite, without building the host C++.
  - Every pull request runs lint. Code changes also check the generated protocol files. On docs-only
    changes this job runs the doc budgets and leak scan. Otherwise the Python suite covers them.
  - The web, client and npm package checks and the web build run when `web` changed.
- **Python suite** (`mise run test-all`) runs on changes outside docs. It prepares the build image while
  installing dependencies and building the host C++ through ccache.
  Only `main` saves the mise and ccache caches, so a pull request restores them and never evicts them.
- **Web app in Chrome** (`mise run web-e2e`) runs when `web` changed. The rig's own hang bound runs when the rig
  changed.
- **Firmware and site** runs when `site` changed (the firmware's inputs or the site's). It does three things:
  - Preview and production start pulling the pinned image during tool setup. Both build and verify the
    product `os.ldr` in that container while the host installs the site dependencies. The bytes match any
    contributor's build of the same tree.
  - It builds the site with that image staged as the preview and smoke-tests it with `wrangler pages dev`.
  - For pull requests, including forks, it saves the checked site as the `pages-preview` artifact for three days.
- **Python package** builds `xyf` and checks it on Linux and Windows when `pypi` changed ([pypi.md](pypi.md)).
- **CI passed** waits for all of them. It fails when any job failed or was cancelled; a skipped job was not
  needed. It is the one check a merge requires, so a merge never waits on a path list.

Other workflows:

- `preview.yml` runs after successful pull request CI. GitHub asks a maintainer to approve outside contributors'
  workflows before CI runs. Review the changes, including workflow files, before approval. No second approval is
  needed for a preview. The publisher uses only code and tools from `main`. It matches the run's repository,
  branch and commit to an open pull request into `main`, checks the static files and preview pin, deploys to
  `pr-<number>` on Cloudflare Pages and updates a single comment. No site artifact means no deployment.
  Check **Deploy the preview** separately from **CI passed** if the link is missing.
- `pages.yml` deploys the site from `main` ([web/docs/release.md](../../web/docs/release.md)).
- `pypi.yml` publishes `xyf`.
- `npm.yml` publishes the TypeScript client.
- `toolchain-image.yml` builds the build image ([dev tools](dev-tools.md#docker)).

The package and production jobs run in the `pypi`, `npm` and `production` environments, which limit the refs they run
for. Every action is pinned to a full commit SHA, and Dependabot proposes updates weekly.
