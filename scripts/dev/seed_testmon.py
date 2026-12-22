#!/usr/bin/env python3
"""Seeds a fresh worktree's testmon data from the newest .testmondata of a sibling worktree (mise run test-changed).

    uv run scripts/dev/seed_testmon.py

Without data, the first `pytest --testmon` runs every test. testmon decides what to rerun from content (never paths or
timestamps), so data made at another commit is sound: Python that differs there makes its tests rerun, and results count
only for the same C++ and other files testmon does not see (tests/conftest.py untraced(): an environment each).
Does nothing when this checkout has data, or no worktree has any. The copy is
sqlite's own backup, a consistent snapshot even while another run writes.
"""

import sqlite3
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = '.testmondata'
KEPT = 20  # the newest environments copied, about 0.5 MB each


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
    dst.execute('PRAGMA foreign_keys = ON')  # an environment's results go with it
    with dst:
        dst.execute(
            'DELETE FROM environment WHERE id NOT IN (SELECT id FROM environment ORDER BY id DESC LIMIT ?)', (KEPT,)
        )
    print('testmon: seeded from %s' % source.parent)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
