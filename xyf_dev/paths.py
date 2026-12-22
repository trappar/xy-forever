"""Where XY Forever's private inputs and outputs live (outside every checkout).

The private root is, in order: XYF_PRIVATE; "private" in the main checkout's gitignored xyf.local.json
(written by `scripts/dev/setup.py init --private DIR`); ../private next to the main checkout. Firmware, keys,
builds and device reports never enter git. The main checkout is this checkout in a plain clone; in a
`git worktree` it is the checkout that holds the shared .git (main_checkout), so a worktree anywhere finds
the same private root and xyf.local.json as the main checkout. The Blackfin toolchain is in the build image
(xyf_dev/build/container.py).
"""

import json
import os
import re
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


def main_checkout(repo=REPO):
    """repo itself when its .git is a folder (a plain clone) or absent; for a worktree (.git is a file), the
    folder holding `git rev-parse --git-common-dir` when that is a .git folder, else repo (git missing, a bare
    repository, a submodule)."""
    repo = Path(repo)
    if not (repo / '.git').is_file():
        return repo
    try:
        common = subprocess.run(
            ['git', 'rev-parse', '--git-common-dir'], cwd=str(repo), capture_output=True, text=True, check=True
        ).stdout.strip()
    except OSError, subprocess.CalledProcessError:
        return repo
    common = (repo / common).resolve()
    return common.parent if common.name == '.git' and common.is_dir() else repo


MAIN = main_checkout()  # REPO in a plain clone
LOCAL_CONFIG = MAIN / 'xyf.local.json'  # the main checkout's settings (gitignored): {"private": DIR}


def configured(key, config=None):
    """A folder recorded in the local config (`scripts/dev/setup.py init --private/--toolchain DIR`), or None."""
    config = LOCAL_CONFIG if config is None else config
    try:
        value = json.loads(Path(config).read_text()).get(key)
    except FileNotFoundError:
        return None
    return Path(value).expanduser().resolve() if value else None


def private_root(environ=os.environ, config=LOCAL_CONFIG, main=MAIN):
    """XYF_PRIVATE, else the local config's "private", else ../private next to the main checkout."""
    if environ.get('XYF_PRIVATE'):
        return Path(environ['XYF_PRIVATE']).expanduser().resolve()
    return configured('private', config) or (Path(main).parent / 'private').resolve()


def leak_patterns(config=LOCAL_CONFIG):
    """The local config's "leak_patterns": extra regexes (the maintainer's name, emails) that
    tests/test_no_leaks.py refuses in tracked files, kept out of the repository. [] without a config."""
    try:
        value = json.loads(Path(config).read_text()).get('leak_patterns', [])
    except FileNotFoundError:
        return []
    if not (isinstance(value, list) and all(isinstance(v, str) for v in value)):
        raise ValueError('%s: "leak_patterns" must be a list of regex strings' % config)
    return value


PRIVATE_ROOT = private_root()

FIRMWARE = PRIVATE_ROOT / 'firmware'
STOCK_121 = FIRMWARE / 'stock-1.2.1'  # os.ldr + bootloader.ldr: build and test inputs
DECRYPTED = FIRMWARE / 'decrypted'  # decrypted official packages (1.1.33, 1.2.1, 1.2.5)
# stock content/op1_factory.json of 1.2.1: from a decrypted package, else the copy `setup.py fixtures`
# takes from public open-xy (the same bytes, checked)
CATALOG_121 = next(
    (
        p
        for p in (
            DECRYPTED / 'opxy_firmware_1_2_1/extracted/firmware/blackfin/content/op1_factory.json',
            STOCK_121 / 'op1_factory.json',
        )
        if p.is_file()
    ),
    STOCK_121 / 'op1_factory.json',
)
XYF = PRIVATE_ROOT / 'xy-forever'
STATUS = XYF / 'status'  # your local status notes (index README.md: docs/maintain/status-template.md)
BUILDS = XYF / 'builds'  # build outputs (xyf-build --out BUILDS/<name>)
RECOVERY = XYF / 'recovery'  # dev-menu kits: known-good build, stock 1.2.1
FIXTURES = XYF / 'fixtures'  # files some tests read (they skip when absent)
REPORTS = XYF / 'reports'  # device report files (census dumps)
DEVICE_LOCK = (
    XYF / 'device.lock'
)  # held while a host tool talks to the OP-XY (clients/python/src/xy_forever/device_lock.py)
ANALYSIS = XYF / 'analysis'  # reverse-engineering evidence (FINDINGS.md per study)
LISTING_121 = ANALYSIS / 'bootloader-121-listing'  # 1.2.1 bootloader image + annotated listing
PREVIEWS = XYF / 'previews'  # ui_preview.py output
SESSIONS = XYF / 'sessions'  # scratch state of device sessions (scripts/)
OPEN_XY_UPSTREAM = XYF / 'open-xy-upstream'  # a fresh clone of upstream open-xy (never ../open-xy); its users
# need the pinned SDK commit in it and skip without it


BUILD = REPO / 'build'  # a checkout's own firmware output (gitignored: never committed)


def private_output(path):
    """Accept an output path only under the private root or this checkout's gitignored build/ folder."""
    path = Path(path).expanduser().resolve()
    if not (path.is_relative_to(PRIVATE_ROOT) or path.is_relative_to(BUILD)):
        raise ValueError('Firmware output must be under the private root (%s) or %s' % (PRIVATE_ROOT, BUILD))
    return path


IMAGE_NAME = re.compile(r'[0-9a-f]{8}')  # a build folder's name: its image (hello image=)
PRODUCT = BUILD / 'product'  # this checkout's own product build and --verify (scripts/dev/firmware_cache.py: cached)
REQUIRE_BUILD = 'XYF_REQUIRE_BUILD'  # set (check.py's suite): a test that needs a verified build fails without one
REQUIRE_CONTAINER = (
    'XYF_REQUIRE_CONTAINER'  # set (check.py, CI): a test that needs the build container fails without it
)


def verified(folder):
    """The manifest of a product build folder that passed --verify (verification.json), else None."""
    folder = Path(folder)
    try:
        v = json.loads((folder / 'verification.json').read_text())
        m = json.loads((folder / 'manifest.json').read_text())
    except OSError, ValueError:
        return None
    if not (
        v.get('passed') is True
        and v.get('mode') == 'xyf-product'
        and str(m.get('candidate_sha256', '')).startswith(str(m.get('image')))
        and (folder / 'candidate.ldr').is_file()
    ):
        return None
    return m


def build_image(folder):
    """(image, manifest) of a verified product build folder named by its image (the first 8 hex digits of its
    candidate's SHA-256, xyf_build.py image_name), else None."""
    folder = Path(folder)
    m = verified(folder) if IMAGE_NAME.fullmatch(folder.name) else None
    return (folder.name, m) if m and m.get('image') == folder.name else None


def name_by_image(out):
    """Moves a built and verified folder to BUILDS/<image> (replacing an older copy of the same image) and
    returns the new path."""
    image = json.loads((Path(out) / 'manifest.json').read_text())['image']
    target = BUILDS / image
    if Path(out).resolve() != target.resolve():
        if target.exists():
            import shutil

            shutil.rmtree(target)
        Path(out).rename(target)
    return target


def verified_build():
    """(folder, None) for the verified product build of this checkout's sources, else (None, why).

    This checkout's own build/product comes first: no other checkout writes it, so a worktree that builds the same
    image from other sources (and replaces BUILDS/<image>) cannot take it away. Else the newest BUILDS/<image>
    of these sources (a setup.py build). The manifest's source hashes must still match, as with --verify."""
    from xyf_dev.build import xyf_build

    source = xyf_build.source_hashes()
    own = verified(PRODUCT)
    if own and own.get('source_sha256') == source:
        return PRODUCT, None
    # Fresh worktrees can share hundreds of builds. Read manifests newest first, stopping at the first match.
    candidates = []
    for d in BUILDS.glob('*'):
        if not IMAGE_NAME.fullmatch(d.name):
            continue
        try:
            candidates.append(((d / 'verification.json').stat().st_mtime, d))
        except OSError:  # missing, or another worktree is replacing this build
            continue
    for _, d in sorted(candidates, reverse=True):
        named = build_image(d)
        if named and named[1].get('source_sha256') == source:
            return d, None
    if own:
        why = '%s is of other sources (changed since it was built)' % PRODUCT
    elif PRODUCT.exists():
        why = '%s did not pass --verify' % PRODUCT
    else:
        why = 'no %s' % PRODUCT
    return None, "no verified product build of this checkout's sources: %s; mise run verify makes one" % why


def newest_verified_build():
    """The verified product build of this checkout's sources (verified_build()), else None."""
    return verified_build()[0]
