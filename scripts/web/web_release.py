#!/usr/bin/env python3
"""Pin and stage XY Forever's os.ldr for the web app's install page.

    uv run scripts/web/web_release.py [BUILD] --notes "What changed in this release"
    uv run scripts/web/web_release.py --check   (the staged image matches the pin; exit 1 when not)

The page installs only the image whose SHA-256 web/src/install/release.json pins, fetched from its own origin at
release/os.ldr. This script takes a verified product build (builds/<image>/, `uv run xyf-build --verify` passed),
writes the pin (commit it in a release pull request) and copies candidate.ldr to web/public/release/os.ldr, which
Vite serves and builds into dist/ (gitignored: a build output, never committed). Builds are deterministic, so the
pinned image can be rebuilt from its commit, with or without the stock files (pins/stock_facts.json).

The pin also names the USB protocol the image speaks (`protocol`, read from the hello text it carries): the web app's
client manages no device older than OLDEST_PROTOCOL, and a web test keeps that floor at or below the pinned release's.
"""

import argparse
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

from xyf_dev import paths
from xyf_dev.build import release

ROOT = Path(__file__).resolve().parents[2]

PIN = ROOT / 'web/src/install/release.json'
STAGED = ROOT / 'web/public/release/os.ldr'
SCHEMA = 1


HELLO_PROTOCOL = re.compile(rb'XYF1;service=usb;role=b;proto=(\d+\.\d+);')


def protocol_of(data):
    """The protocol an XY Forever image speaks, from the hello text it carries; None when it carries none."""
    found = {m.group(1) for m in HELLO_PROTOCOL.finditer(data)}
    return found.pop().decode('ascii') if len(found) == 1 else None


def pin_of(data):
    digest = hashlib.sha256(data).hexdigest()
    pin = {'schema': SCHEMA, 'version': release.VERSION, 'image': digest[:8], 'sha256': digest, 'bytes': len(data)}
    protocol = protocol_of(data)
    return dict(pin, protocol=protocol) if protocol else pin


def check(pin_path=PIN, staged=STAGED):
    """None when the staged image matches the pin, else why not."""
    pin = json.loads(pin_path.read_text())
    if not pin.get('sha256'):
        return 'no release pinned in %s' % pin_path
    if not staged.is_file():
        return 'nothing staged at %s: run uv run scripts/web/web_release.py BUILD' % staged
    actual = pin_of(staged.read_bytes())
    if pin['sha256'] != actual['sha256']:
        return 'the staged image is not the pinned %s' % pin.get('image', 'release')
    if any(pin.get(key) != actual.get(key) for key in ('schema', 'image', 'bytes', 'protocol')):
        return 'the release pin has incorrect schema, image, byte count or protocol'
    return None


def stage(build, pin_path=PIN, staged=STAGED, *, notes=None):
    """Pins and stages a verified product build with the notes the update page shows."""
    manifest = paths.verified(build)  # builds/<image>/ or a checkout's build/product
    if not manifest:
        raise ValueError('%s is not a verified product build folder' % build)
    pin = pin_of((Path(build) / 'candidate.ldr').read_bytes())
    if 'protocol' not in pin:
        raise ValueError('%s/candidate.ldr carries no hello text naming its protocol' % build)
    if pin['version'] != manifest.get('version'):
        raise ValueError('the build is release %s, this checkout %s' % (manifest.get('version'), pin['version']))
    if notes is None and pin_path.is_file():
        previous = json.loads(pin_path.read_text())
        if previous.get('version') == pin['version']:
            notes = previous.get('notes')
    if not isinstance(notes, str) or not notes.strip():
        raise ValueError('give --notes describing what changed in this release')
    pin['notes'] = notes.strip()
    pin_path.write_text(json.dumps(pin, indent=2) + '\n')
    staged.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(Path(build) / 'candidate.ldr', staged)
    return pin


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument(
        'build', nargs='?', type=Path, help='defaults to the newest verified product build of this source'
    )
    parser.add_argument('--notes', help='release changes shown on the Device page')
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    if args.check:
        why = check()
        print(why or 'staged image matches the pin')
        return 1 if why else 0
    build = args.build or paths.newest_verified_build()
    if build is None:
        print(paths.verified_build()[1])
        return 1
    try:
        pin = stage(build, notes=args.notes)
    except ValueError as error:
        print('refused: %s' % error)
        return 1
    print(
        'pinned %s (%s, protocol %s, %d bytes) in %s; staged %s'
        % (pin['image'], pin['version'], pin['protocol'], pin['bytes'], PIN.relative_to(ROOT), STAGED.relative_to(ROOT))
    )
    return 0


if __name__ == '__main__':
    sys.exit(main())
