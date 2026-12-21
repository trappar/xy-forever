# The developer package on PyPI

Part of [Operating the device](../OPERATING.md). The package: `xy-forever` on PyPI, the `xyf` command (#284;
[firmware development](../develop/firmware.md)). Its page is `clients/python/README.md`.

## What goes in

`clients/python/` is the package's project, a uv workspace member of the repository's: its inputs are that folder
alone, and the package is `src/xy_forever/`, whatever it holds. `scripts/dev/xyf_dist.py build` runs `uv build` there
(the version in `XYF_VERSION`, read by `version.py`): a pure Python wheel and an sdist, source only, no Teenage
Engineering bytes. Its `LICENSE` is a copy of the repository's (the check compares them). The package runs on Python
3.11, Open-XY's minimum: the root `pyproject.toml` lints `clients/python/` as 3.11 (`per-file-target-version`).

It imports only itself, the standard library and its dependencies, never the repository's tooling (`xyf_dev/`) or
scripts: `tests/test_xyf_dist.py` reads every import, a function's too. A module the package needs moves into it. In
this repository its device lock finds the private folder through the `xy_forever.private_root` entry point that the
root `pyproject.toml` registers (`xyf_dev/paths.py`); an xyf installed from PyPI has none, so it takes no lock unless
`XYF_PRIVATE` is set.

## The check

CI's Python package jobs (`.github/workflows/ci.yml`) run on every pull request that touches `clients/python/`,
`LICENSE`, the script or `.github/`. They build the package on Linux, then run `xyf_dist.py check` on
Linux and on Windows (uv only there, no repository environment): the wheel holds exactly
`src/xy_forever/`'s modules and the repository's `LICENSE` and stays small, a new Python 3.11 environment installs it, `xyf --help`, `xyf --version` and every module import run there, and `xyf logs` against a stand-in
OP-XY whose HELLO names protocol 1.4 stops with the mismatch line (exit 2). The simulator needs the private stock
bootloader, which CI never has.

## Versions and publishing

The package has its own version numbers, separate from XY Forever's. `.github/workflows/pypi.yml` builds and
checks it again on Linux and publishes it only when its inputs changed (`xyf_dist.py plan`, `git diff` of the
inputs):

- **A push to `main`** whose inputs differ from the commit of the newest dev version on PyPI publishes a
  pre-release `NEXT.devN`, N the commit count of `main` (unique and increasing). Diffing against what was
  published, not the push's previous commit, means that a run that failed or was cancelled is caught up by the next one.
  Only `pip install --pre xy-forever` takes it.
- **An XY Forever release** (a published, non-prerelease GitHub release, tag `v*`) publishes the normal version
  `NEXT` when the inputs changed since the last normal one, then tags that commit `xyf-vNEXT`. No change: nothing.
- `NEXT`: `clients/python/version.py`'s `FLOOR`, or the patch after the newest `xyf-v` tag when that one is not
  lower. Raise `FLOOR` by hand for a minor or major step.

A pull request never publishes. The publish job runs only for those two events, in the `pypi` environment (limited to
`main` and `v*` tags), through PyPI trusted publishing (OIDC; the PyPI publisher names this repository, `pypi.yml`
and the environment), so no token is stored. A separate job with write access makes the `xyf-v` tag. A failed publish is retried by re-running its workflow run.
