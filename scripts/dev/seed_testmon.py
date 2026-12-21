#!/usr/bin/env python3
"""Seeds a fresh worktree's testmon data from the newest .testmondata of a sibling worktree (mise run test-changed).

    uv run scripts/dev/seed_testmon.py

Without data, the first `pytest --testmon` runs every test (about 30 s). testmon decides what to rerun from content
fingerprints of the files each test used (never paths or timestamps), so data made at another commit is sound: a file
that differs there makes its tests rerun. Does nothing when this checkout has data, or no worktree has any. The copy is
sqlite's own backup, a consistent snapshot even while another run writes.
"""

import sqlite3
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = '.testmondata'


def worktrees():
    out = subprocess.run(['git', 'worktree', 'list', '--porcelain'], cwd=ROOT, capture_output=True, text=True).stdout
    return [Path(line[9:]) for line in out.splitlines() if line.startswith('worktree ')]


def main():
    if (ROOT / DATA).exists():
        return 0
    found = [p / DATA for p in worktrees() if p.resolve() != ROOT and (p / DATA).is_file()]
    if not found:
        return 0
    source = max(found, key=lambda p: p.stat().st_mtime)
    src, dst = sqlite3.connect('file:%s?mode=ro' % source, uri=True), sqlite3.connect(ROOT / DATA)
    with dst:
        src.backup(dst)
    print('testmon: seeded from %s' % source.parent)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
