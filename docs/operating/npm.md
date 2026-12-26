# The TypeScript client on npm

Part of [Operating the device](../OPERATING.md). The package: `xy-forever` on npm, built from `clients/ts`
([its README](../../clients/ts/README.md), the package's page there too). Its PyPI namesake is the developer package
([pypi.md](pypi.md)).

## What goes in

`pnpm pack` in `clients/ts` builds `dist/` first (`prepack`: `tsc -p tsconfig.build.json`, JavaScript and `.d.ts`
without what is marked `@internal`; then `scripts/browser-file.ts`, `dist/xy-forever.mjs`: the public entry as one browser
module, for sites without a bundler such as Open-XY's) and packs `dist/`, `docs/`, the README and the repository's LICENSE. The published `exports` come from
`publishConfig.exports` and name only built files: `.`, `./node` and `./dev`. The workspace's
own `exports` point at the TypeScript source and add two entries only this repository uses, never published: `./app`
(what only the web app shows or uses) and `./test/*` (the simulators and relay).

## The check

`clients/ts/scripts/pack-check.ts` packs the client, installs the tarball with npm into a new project outside the
repository, type-checks a browser-style file (DOM, no Node types) and a Node file (`./node`, `./dev`)
with plain `tsc`, `docs/open-xy.mjs` too, and imports every published entry in Node, the workspace-only ones refused.
`dist/xy-forever.mjs` has to export what the public entry does, import nothing and hold the licence. CI's
checks job runs it when the web app or client changes; the publish workflow runs it on the tarball it publishes.

## Versions and publishing

The version is `clients/ts/package.json`'s, 0.x, separate from XY Forever's and the PyPI package's. Its README
names the protocol spec each release is generated from. To publish: raise the version (and the README's protocol
table when `protocol/v1.json` moved), merge, then tag that commit `npm-vX.Y.Z` and push the tag.
`.github/workflows/npm.yml` checks that the tag names the package's version, runs the check and publishes the
tarball with provenance through npm trusted publishing (OIDC; the trusted publisher on npmjs.com names this
repository and `npm.yml`), in the `npm` environment (limited to `npm-v*` tags), so no token is stored. A failed publish is retried by re-running its
workflow run.
