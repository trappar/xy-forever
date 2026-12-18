#!/usr/bin/env python3
"""Check that the working tree builds the same firmware as a git ref.

    uv run scripts/neutral.py [REF]        (mise run neutral [REF]; default REF: HEAD)

Builds every mode from REF (a clean export, cached per commit) and from the
working tree, then compares the SHA-256 of each candidate. The mods check stops
after linking, so compare its module.bin instead. Exit status: 0
when all match, 1 otherwise. A build whose own verification fails is reported
but still compared. A mode that REF cannot build (a mode added since) is shown as
"new" and not compared. Build outputs go to <private>/xy-forever/sessions/neutral/
(<private>/xy-forever/sessions/neutral/<worktree name>/ for a worktree not named xy-forever)
(the working tree's and the last REF's; older ones are removed), so a difference
can be traced by comparing the two module.asm files. No device is involved.

A clean working tree compared with HEAD is HEAD: "same" at once, nothing built. The working tree's product
build goes through Turborepo's firmware cache (scripts/firmware_cache.py: unchanged, restored in about 0.2 s,
the same build `mise run check` verified); on a clean tree its other modes are cached per tree, as REF's are
per commit.
"""

import argparse
import hashlib
import io
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

import firmware_cache

from xy_forever import container
from xy_forever.paths import SESSIONS
from xy_forever.xyf_build import MODES, MODS_MODE

ROOT = Path(__file__).resolve().parents[1]


def git(*args):
    return subprocess.run(['git', *args], cwd=ROOT, check=True, capture_output=True).stdout


def output_digest(out, mode):
    """Hash the linked module for the compile-only mods check and the packaged image for every other mode."""
    artifact = out / ('module.bin' if mode == MODS_MODE else 'candidate.ldr')
    if not artifact.is_file():
        return None
    with artifact.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def build(source, out):
    """Build one mode of source into out, in the build container; returns (output sha or None, 'ok' or the last
    error line)."""
    mode = out.name
    if out.exists():
        shutil.rmtree(out)
    argv = ['python', '-m', 'xy_forever.xyf_build', '--' + mode, '--out', container.OUT + '/' + mode]
    run = container.run(argv, root=source, out=out.parent, capture_output=True, text=True)
    digest = output_digest(out, mode)
    return digest, 'ok' if run.returncode == 0 else (run.stderr.strip().splitlines() or ['failed'])[-1]


def result_of(out):
    """A finished build's recorded result (written by build_all), or None."""
    note = out / 'neutral.txt'
    if not note.is_file():
        return None
    digest, status = note.read_text().split('\n', 1)
    if out.name == MODS_MODE and digest == '-':
        return None  # Older runs looked for candidate.ldr even in a successful link-only build.
    return digest, status


def cached_product():
    """(candidate sha or '-', status) of the working tree's product build, through the firmware cache."""
    run = subprocess.run(
        [sys.executable, str(ROOT / 'scripts/firmware_cache.py'), 'build'], cwd=ROOT, capture_output=True, text=True
    )
    digest = output_digest(firmware_cache.OUT, 'xyf-product')
    if run.returncode or not digest:
        return '-', ((run.stderr or run.stdout).strip().splitlines() or ['failed'])[-1]
    return digest, 'ok (the firmware cache)'


def build_all(source, base, cached=False, known=None):
    results = {}
    for mode in MODES:
        out = base / mode
        results[mode] = (known or {}).get(mode) or (cached and result_of(out)) or None
        if results[mode] is None:
            digest, status = build(source, out)
            out.mkdir(parents=True, exist_ok=True)  # a build that refused its mode made no folder
            (out / 'neutral.txt').write_text((digest or '-') + '\n' + status)
            results[mode] = (digest or '-', status)
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('ref', nargs='?', default='HEAD', help='git ref to compare with (default: HEAD)')
    args = parser.parse_args()
    commit = git('rev-parse', '--verify', args.ref + '^{commit}').decode().strip()
    clean = not git('status', '--porcelain').strip()
    if clean and commit == git('rev-parse', 'HEAD').decode().strip():
        print('neutral: the working tree is clean and REF is HEAD: same, nothing to build')
        return 0
    work = SESSIONS / 'neutral'
    if ROOT.name != 'xy-forever':  # a separate git worktree gets its own folder
        work = work / ROOT.name
    tree = 'tree-' + git('rev-parse', 'HEAD^{tree}').decode().strip()[:12] if clean else 'worktree'
    for old in work.glob('*'):  # keep one ref's builds and one tree's (about 50 MB each)
        if old.is_dir() and old.name not in (commit[:12], tree) and not old.name.startswith('xyf-'):
            shutil.rmtree(old)
    with tempfile.TemporaryDirectory() as tmp:
        tarfile.open(fileobj=io.BytesIO(git('archive', commit))).extractall(tmp)
        before = build_all(Path(tmp), work / commit[:12], cached=True)
    after = build_all(ROOT, work / tree, cached=clean, known={'xyf-product': cached_product()})
    same = True
    print('%-16s %-14s %-14s %s' % ('mode', args.ref[:14], 'working tree', 'result'))
    for mode in MODES:
        (old, old_status), (new, new_status) = before[mode], after[mode]
        added = old == '-' and old_status != 'ok' and new != '-'  # REF could not build this mode
        match = old == new and old != '-'
        same = same and (match or added)
        print('%-16s %-14s %-14s %s' % (mode, old[:12], new[:12], 'new' if added else 'same' if match else 'DIFFERENT'))
        # A build that fails its own verification still leaves a candidate: say so.
        if old_status != 'ok':
            print('    %s build: %s' % (args.ref, old_status))
        if not new_status.startswith('ok'):
            print('    working tree build: ' + new_status)
    print(
        'neutral: every output REF also builds is unchanged'
        if same
        else 'NOT neutral: compare %s/<mode>/module.asm with %s/<mode>/module.asm' % (work / commit[:12], work / tree)
    )
    return 0 if same else 1


if __name__ == '__main__':
    sys.exit(main())
