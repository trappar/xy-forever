# Release and Cloudflare Pages

The images the web app installs — Stable, Canary and Preview — and its deployment ([the web app](../README.md)).

## The release image

Install and Update use the `os.ldr` whose SHA-256 `src/install/release.json` pins, fetched from this site at
`release/os.ldr`. `uv run scripts/web/web_release.py [BUILD] --notes "What changed"` (from the repository root) takes a verified product
build, writes the pin (committed in a release pull request) and stages the image in `public/release/` (gitignored);
`--check` says whether the staged image matches the pin. Without a pin the page says there is nothing to install.
The pin names the USB protocol the image speaks (`protocol`, read from its hello text); `test/install.test.ts` fails
while the client's `OLDEST_PROTOCOL` is newer, since the site would then lock out every owner of the release it
installs. Raise the floor only in the release pull request that pins a release speaking it.

## Canary and preview builds

Every Cloudflare Pages deployment bakes the commit's own verified product `os.ldr` directly into the site via the shared
`.github/actions/build-firmware` action (in the pinned GHCR build container, without stock files) and
`uv run scripts/web/web_canary.py stage`. No GitHub canary prereleases are created.

- **Canary (live site, `.github/workflows/pages.yml`)**: opt-in and experimental, built from the pushed `main` commit
  and staged under `web/public/canary/{os.ldr,release.json}` with `channel: "canary"`. When the built image matches the
  pinned stable image, `web/public/canary/` is left empty and the site offers Stable only.
- **Preview (PR previews, `.github/workflows/ci.yml`)**: built from the pull request merged with its base, labeled with the head commit and always
  staged under `web/public/canary/{os.ldr,release.json}` with `channel: "preview"` (even when its bytes match Stable).
  Preview deployments select the preview build by default on both Install and Device, while still letting the user switch
  to Stable.

A canary or preview pin uses the stable pin's fields plus `channel` (`"canary"` or `"preview"`), `commit` (40-hex SHA)
and `date` (the commit's UTC ISO 8601 timestamp). `web_canary.py stage` also writes the stable pin to
`web/public/release/release.json`.

`mise run web` stages releases for the dev server first (`uv run scripts/web/web_canary.py dev`): it downloads the pinned
stable `v<version>` `os.ldr` from GitHub once if missing, then fetches the live site's canary from
`https://xy-forever.trappar.com/canary/` (checking its pin and SHA-256). Without `gh`, offline, or if the live site has
no canary, it logs one line and the dev server starts anyway.

Builds between releases share a version, so the app tells canaries and previews apart by image: an update is offered
when the OP-XY runs another image of that version or an older version, and the update ends only when the restarted
OP-XY reports the chosen image. Channel switches (Stable to Canary/Preview, or back to Stable's version) work the same
way.

## Preview a release

The production origin is `https://xy-forever.trappar.com`. The app, `/release/os.ldr`, `/canary/os.ldr` (when staged),
and the project and third-party notices at `/LICENSES.txt` all come from `web/dist/`, which GitHub Actions uploads with Direct Upload.
Browsers keep `/assets/*` (named by content hash) for good (`web/public/_headers`); everything else is checked again on
each visit. Each page's HTML preloads its own code, styles and the fonts (`staticSite` in `vite.config.ts`).

From the repository root, stage the `os.ldr` matching the checked-in pin in `web/public/release/`.
Check the pin and optionally stage a built artifact (`os.ldr` + `manifest.json`) with `web_canary.py stage` (or
`uv run scripts/web/web_release.py --check` for Stable only), build the site, and serve the built files locally with
Wrangler:

```sh
uv run scripts/web/web_canary.py stage build/artifact --commit "$(git rev-parse HEAD)" --channel canary
pnpm --filter xy-forever-web run build
pnpm --filter xy-forever-web run serve:pages
```

With the preview running, run `pnpm --filter xy-forever-web run smoke:pages` in another terminal
with Chrome installed. It checks direct links, reloads, back and forward navigation, missing
routes and assets, the Install page's download of the pinned image, and the canary or preview build when staged.

## Configure deployment

To create an empty [Direct Upload project](https://developers.cloudflare.com/pages/get-started/direct-upload/),
sign in with `pnpm --filter xy-forever-web exec wrangler login` and run
`pnpm --filter xy-forever-web exec wrangler pages project create xy-forever --production-branch=main`
(Wrangler is a dev dependency of `web/`, at the version `pnpm-lock.yaml` pins).
Add `xy-forever.trappar.com` in the project's
[Custom domains](https://developers.cloudflare.com/pages/configuration/custom-domains/) settings.

In the GitHub repository, open **Settings → Secrets and variables → Actions**. Add
`CLOUDFLARE_API_TOKEN` as a **repository secret** and `CLOUDFLARE_ACCOUNT_ID` as a
**repository variable**. Give the [API token](https://developers.cloudflare.com/pages/how-to/use-direct-upload-with-continuous-integration/)
the **Account → Cloudflare Pages → Edit** permission scoped to the account that owns the Pages project.

## When the site deploys

The site follows `main`. **Deploy the site** (`.github/workflows/pages.yml`) runs on `main` in the `production` environment when:

- a push to `main` changes what the site build or firmware build reads (`web/` outside tests/docs, `clients/ts/`,
  `target/`, `native/`, the firmware build's Python (`xyf_dev/build/` and what it imports), `third_party/`, `pins/`, license
  files, lockfiles, `scripts/web/`, the workflow or `.github/actions/`);
- someone chooses **Run workflow** on `main`.

For pull requests that build the site, **Firmware and site** saves the smoke-tested files. After CI passes,
**Deploy the preview** (`.github/workflows/preview.yml`) publishes those files to the `pr-<number>` branch and
posts the preview links. This includes forks once their workflows are approved. Only the publisher on `main`
uses the Cloudflare token for previews. Treat the preview site and its firmware as pull request code.

To retry a failed upload while the artifact is available (three days), rerun **Deploy the preview**. For
an expired artifact, rerun all CI jobs on the pull request. A closed pull request or an older head is skipped.

## Deploy an approved release

Attach the verified `os.ldr` to the repository's GitHub release tagged `v<version>`, where
`<version>` matches `web/src/install/release.json` on `main`. The merge that changes the pin deploys it; a deploy
fails while the pinned asset is missing, so attach it first, or run the workflow on `main` once it is attached.

The workflow builds `os.ldr` for `main`, downloads the pinned release asset with GitHub's built-in token, verifies the
image, stages the canary (skipping it when identical to Stable), builds and smoke-tests the site with Wrangler, and
uploads the checked output to the `xy-forever` project's production branch.

Open the production HTTPS site, reload the Install page and compare the SHA-256 of
`/release/os.ldr` with the release pin.
