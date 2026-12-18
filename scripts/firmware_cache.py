#!/usr/bin/env python3
"""The product build and its --verify through Turborepo's local cache (mise run build, verify; check.py).

    uv run scripts/firmware_cache.py build [--force]     the product build into build/product (gitignored)
    uv run scripts/firmware_cache.py verify [--force]    the build, then xyf-build --verify of it
    uv run scripts/firmware_cache.py mods [--force]      #414: xyf-build --xyf-mods-check into build/mods-check
    uv run scripts/firmware_cache.py key                 the outside-the-checkout part of the cache key

Turborepo (turbo.json: //#firmware-build, //#firmware-verify, //#firmware-mods: the build's inputs) hashes the files the build reads in the checkout
(its inputs: xyf_build.py own_sources(), which tests/test_firmware_cache.py holds turbo.json to) and, through
XYF_BUILD_KEY, the rest: the stock pair's SHA-256 and the Python dependencies the container installs (uv.lock). The
build image (the Blackfin tools and the Python that run the build, xy_forever/container.py) is toolchains.json's
"image", one of the inputs. This script computes the key on every run, so nobody has to set it. The cache stays on
the host: a hit never starts the container. Same hash: turbo restores build/product and
replays the logs in about 0.2 s; else it runs the task. A failed task (a build or --verify that exits non-zero)
is never cached. A hit restores bytes that already passed --verify (a build runs it before it finishes).
The cache is local only: .turbo/cache of the main checkout, shared by its worktrees (gitignored; remote caching is
off in turbo.json and here), as it holds Teenage Engineering-derived bytes. --force runs the tasks past the cache; deleting .turbo/ clears it.

run-build, run-verify and run-mods are the task commands turbo runs (package.json scripts): xyf-build in the container.
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from xy_forever import container, dev_tools, paths, toolchain

ROOT = Path(__file__).resolve().parents[1]

OUT = paths.PRODUCT  # the task's output (turbo.json outputs), gitignored
MODS_OUT = paths.BUILD / 'mods-check'  # #414: the mods check's (mods-check.json; never packaged)
TASKS = {'build': 'firmware-build', 'verify': 'firmware-verify', 'mods': 'firmware-mods'}
KEY = 'XYF_BUILD_KEY'
LOG = 'XYF_TURBO_LOG'  # set: Turborepo's whole output, as on a failure (scripts/firmware_cache_proof.py reads it)
TURBO = ROOT / 'node_modules' / '.bin' / ('turbo.cmd' if os.name == 'nt' else 'turbo')
ENV = {'TURBO_TELEMETRY_DISABLED': '1', 'TURBO_NO_UPDATE_NOTIFIER': '1'}
# One cache for every worktree of the clone: the main checkout's. Entries are keyed by content hashes (never paths),
# so a worktree at the same sources restores another's build instead of building it. TURBO_CACHE_DIR overrides it.
CACHE_DIR = 'TURBO_CACHE_DIR'


def file_sha(path):
    try:
        return toolchain.digest(path)
    except OSError:
        return 'missing'


def build_key():
    """A SHA-256 of what the build reads beyond its inputs: the stock pair (outside the checkout) and uv.lock."""
    key = dict(
        stock={name: file_sha(paths.STOCK_121 / name) for name in ('os.ldr', 'bootloader.ldr')},
        python=file_sha(ROOT / 'uv.lock'),
    )
    return hashlib.sha256(json.dumps(key, sort_keys=True).encode()).hexdigest()


def turbo_command(task, force=False):
    """Local cache only (no remote, whatever TURBO_CACHE says); --force writes it without reading it."""
    return [
        str(TURBO),
        'run',
        TASKS[task],
        '--cache=local:' + ('w' if force else 'rw'),
        '--ui=stream',
        '--log-prefix=none',
    ]


def run_turbo(task, force=False):
    install = dev_tools.js_install(ROOT)  # a fresh worktree: Turborepo is a root devDependency
    if install and subprocess.run(install, cwd=ROOT).returncode:
        return 1
    env = dict(os.environ, **ENV, **{KEY: build_key()})
    env.setdefault(CACHE_DIR, str(paths.MAIN / '.turbo' / 'cache'))
    run = subprocess.run(
        turbo_command(task, force), cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
    )
    if run.returncode or os.environ.get(LOG):  # Turborepo's banner and the task's log: when it failed, or asked
        sys.stdout.write(run.stdout)
    print(summary(task, run.returncode, run.stdout))
    return run.returncode


def summary(task, status, output):
    """The one line a run prints: where the output went, its image, and whether the cache had it."""
    if status:
        return 'firmware %s: FAILED (exit %d; the log above)' % (task, status)
    hit = re.search(r'Cached:\s+(\d+) cached, (\d+) total', output)
    how = 'from the cache' if hit and hit.group(1) == hit.group(2) else 'built'
    if task == 'mods':
        try:
            r = json.loads((MODS_OUT / 'mods-check.json').read_text())
            size = 'module %d of %d bytes' % (r['module_bytes'], r['window_bytes'])
        except OSError, ValueError, KeyError:
            size = 'module ?'
        return 'firmware mods: %s (%s, %s)' % (os.path.relpath(MODS_OUT, os.getcwd()), size, how)
    try:
        image = json.loads((OUT / 'manifest.json').read_text())['image']
    except OSError, ValueError, KeyError:
        image = '?'
    return 'firmware %s: %s (image %s, %s)' % (task, os.path.relpath(OUT, os.getcwd()), image, how)


def run_task(task):
    """The task itself (turbo runs it on a miss): a fresh build into OUT, or --verify of OUT."""
    if task in ('build', 'mods'):
        out = OUT if task == 'build' else MODS_OUT
        shutil.rmtree(out, ignore_errors=True)  # xyf_build.py builds only into a fresh folder
        args = ['--xyf-product' if task == 'build' else '--xyf-mods-check', '--out', out]
    else:
        args = ['--verify', '--out', OUT]
    argv = [
        'python',
        '-m',
        'xy_forever.xyf_build',
        *(a if isinstance(a, str) else os.path.relpath(a, ROOT) for a in args),
    ]
    try:
        return container.run(argv).returncode
    except container.ContainerError as e:
        print('firmware %s: %s' % (task, e), file=sys.stderr)
        return 1


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if argv[:1] in (['run-build'], ['run-verify'], ['run-mods']) and len(argv) == 1:
        return run_task(argv[0][4:])
    if argv[:1] == ['key'] and len(argv) == 1:
        print(build_key())
        return 0
    if argv[:1] in (['build'], ['verify'], ['mods']) and argv[1:] in ([], ['--force']):
        return run_turbo(argv[0], force=argv[1:] == ['--force'])
    print(__doc__.split('\n\n')[1], file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main())
