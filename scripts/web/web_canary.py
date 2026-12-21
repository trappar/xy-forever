#!/usr/bin/env python3
"""Canary and preview XY Forever builds for the web app (#301, #477).

    uv run scripts/web/web_canary.py stage ARTIFACT --commit SHA --channel {canary,preview} [--date ISO]
        The Pages deploy (pages.yml: canary) and PR preview (ci.yml: preview): validates ARTIFACT/os.ldr
        against ARTIFACT/manifest.json and the stable pin, copies the stable pin to web/public/release/release.json,
        and stages web/public/canary/{os.ldr,release.json}. For canary, skips staging (emptying web/public/canary/)
        when the built image matches the pinned stable image; for preview, always stages.
    uv run scripts/web/web_canary.py dev
        The dev server (mise run web): downloads the pinned release's os.ldr once if missing, then fetches the live
        site's canary from https://xy-forever.trappar.com/canary/ so Update and Canary builds work locally. What it
        cannot get (no gh, offline, 404) it logs in one line, and the dev server starts anyway.

A canary or preview pin is the stable pin's format (web_release.py) plus channel ('canary' or 'preview'), commit
(40-hex SHA) and date (UTC ISO 8601).
"""

import argparse
import hashlib
import json
import re
import subprocess
import sys
import urllib.error
import urllib.request
from datetime import UTC, datetime
from pathlib import Path

import web_release

from xyf_dev.build import release

ROOT = Path(__file__).resolve().parents[2]
CANARY = ROOT / 'web/public/canary'
STABLE_PIN = ROOT / 'web/public/release/release.json'
PIN = 'release.json'
CHANNELS = ('canary', 'preview')
LIVE_CANARY = 'https://xy-forever.trappar.com/canary'
COMMIT_RE = re.compile(r'[0-9a-f]{40}')
DATE_RE = re.compile(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ')


def commit_date(commit, cwd=ROOT):
    """The commit's UTC ISO 8601 timestamp, falling back to HEAD in shallow checkouts."""
    for ref in (commit, 'HEAD'):
        try:
            out = subprocess.run(
                ['git', 'show', '-s', '--format=%ct', ref], cwd=cwd, check=True, capture_output=True, text=True
            ).stdout
            return datetime.fromtimestamp(int(out.strip()), UTC).strftime('%Y-%m-%dT%H:%M:%SZ')
        except subprocess.CalledProcessError:
            if ref == 'HEAD':
                raise
    raise RuntimeError('unreachable')


def download_release(tag, name, folder, cwd=ROOT):
    subprocess.run(
        ['gh', 'release', 'download', tag, '--pattern', name, '--dir', str(folder), '--clobber'],
        cwd=cwd,
        check=True,
        capture_output=True,
        text=True,
    )
    return Path(folder) / name


def fetch_url(url, timeout=10):
    with urllib.request.urlopen(url, timeout=timeout) as response:
        return response.read()


def canary_pin(data, commit, date, channel='canary'):
    if channel not in CHANNELS:
        raise ValueError('unknown channel %r' % (channel,))
    return dict(web_release.pin_of(data), channel=channel, commit=commit, date=date)


def why_not(pin, data):
    """None when a canary or preview pin matches its os.ldr, else why not."""
    if pin.get('channel') not in CHANNELS or not COMMIT_RE.fullmatch(str(pin.get('commit', ''))):
        return 'its pin names an invalid channel or commit'
    if not DATE_RE.fullmatch(str(pin.get('date', ''))):
        return 'its pin has no date'
    actual = web_release.pin_of(data)
    if any(pin.get(key) != actual[key] for key in ('schema', 'sha256', 'image', 'bytes')):
        return 'its os.ldr is not the one its pin names'
    return None


def built(artifact):
    """The CI build's os.ldr when its manifest names it (a verified product build of this checkout's version)."""
    data = (Path(artifact) / 'os.ldr').read_bytes()
    manifest = json.loads((Path(artifact) / 'manifest.json').read_text())
    if manifest.get('mode') != 'xyf-product' or manifest.get('candidate_sha256') != hashlib.sha256(data).hexdigest():
        raise ValueError('%s/os.ldr is not the product build its manifest names' % artifact)
    if manifest.get('version') != release.VERSION:
        raise ValueError('the build is release %s, this checkout %s' % (manifest.get('version'), release.VERSION))
    return data


def _clear(folder):
    folder.mkdir(parents=True, exist_ok=True)
    for name in ('os.ldr', PIN):
        (folder / name).unlink(missing_ok=True)


def stage(artifact, stable, commit, date, *, channel='canary', folder=CANARY, log=print):
    """Stages a built artifact into folder and returns its pin; None (folder emptied) when canary matches stable."""
    if channel not in CHANNELS:
        raise ValueError('unknown channel %r' % (channel,))
    if not COMMIT_RE.fullmatch(commit):
        raise ValueError('commit must be a 40-hex SHA')
    if not DATE_RE.fullmatch(date):
        raise ValueError('date must be UTC ISO 8601 (YYYY-MM-DDTHH:MM:SSZ)')
    data = built(artifact)
    pin = canary_pin(data, commit, date, channel=channel)
    _clear(folder)
    if channel == 'canary' and pin['image'] == stable['image']:
        log('canary: matches stable image %s, skipped' % stable['image'])
        return None
    (folder / 'os.ldr').write_bytes(data)
    (folder / PIN).write_text(json.dumps(pin, indent=2) + '\n')
    return pin


def fetch_live_canary(stable, fetch=fetch_url, base=LIVE_CANARY, folder=CANARY, log=print):
    """Fetches and validates the live site's canary into folder; returns its pin or None."""
    _clear(folder)
    try:
        raw_pin = fetch(base + '/' + PIN)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        raise
    pin = json.loads(raw_pin.decode('utf-8'))
    data = fetch(base + '/os.ldr')
    why = why_not(pin, data)
    if why:
        log('live canary ignored: %s' % why)
        return None
    if pin['channel'] == 'canary' and pin['image'] == stable['image']:
        return None
    (folder / 'os.ldr').write_bytes(data)
    (folder / PIN).write_text(json.dumps(pin, indent=2) + '\n')
    return pin


def dev(download=download_release, fetch=fetch_url, folder=CANARY, log=print):
    """Stages the pinned release and live canary for the dev server. Never fails: logs what it could not get."""
    pin_path, staged = web_release.PIN, web_release.STAGED
    try:
        stable = json.loads(pin_path.read_text())
        if web_release.check(pin_path, staged):
            staged.parent.mkdir(parents=True, exist_ok=True)
            download('v%s' % stable['version'], staged.name, staged.parent)
        log('release: %s' % (web_release.check(pin_path, staged) or 'staged'))
    except (subprocess.CalledProcessError, OSError, ValueError, RuntimeError) as error:
        log('release not staged for the dev server (%s): its Update offer needs it' % error)
        return
    try:
        canary = fetch_live_canary(stable, fetch=fetch, folder=folder, log=log)
        log('canary: %s' % ('%s (image %s)' % (canary['commit'][:7], canary['image']) if canary else 'none'))
    except (urllib.error.URLError, OSError, ValueError, RuntimeError) as error:
        log('canary not staged for the dev server (%s): offline or unavailable' % error)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    p = commands.add_parser('stage')
    p.add_argument('artifact', type=Path, help='the built firmware artifact folder: os.ldr, manifest.json')
    p.add_argument('--commit', required=True, help='the full 40-hex commit SHA it was built from')
    p.add_argument('--channel', required=True, choices=CHANNELS, help='canary (main deploy) or preview (PR preview)')
    p.add_argument('--date', help='UTC ISO 8601 timestamp (defaults to the commit date)')
    commands.add_parser('dev')
    args = parser.parse_args()
    if args.command == 'dev':
        dev()
        return 0
    if not COMMIT_RE.fullmatch(args.commit):
        parser.error('--commit takes a full 40-hex commit SHA')
    date = args.date or commit_date(args.commit)
    if not DATE_RE.fullmatch(date):
        parser.error('--date takes a UTC ISO 8601 timestamp (YYYY-MM-DDTHH:MM:SSZ)')
    why = web_release.check()
    if why:
        print('refused: %s' % why)
        return 1
    stable = json.loads(web_release.PIN.read_text())
    STABLE_PIN.parent.mkdir(parents=True, exist_ok=True)
    STABLE_PIN.write_text(json.dumps(stable, indent=2) + '\n')
    try:
        pin = stage(args.artifact, stable, args.commit, date, channel=args.channel)
    except ValueError as error:
        print('refused: %s' % error)
        return 1
    print(
        '%s: %s' % (args.channel, '%s (image %s, %s)' % (pin['commit'], pin['image'], pin['date']) if pin else 'none')
    )
    return 0


if __name__ == '__main__':
    sys.exit(main())
