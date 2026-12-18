#!/usr/bin/env python3
"""The work queue, from GitHub issues in both repos (the plan): one line per issue, so the orchestrator reads little.

    uv run scripts/plan.py            yours (in progress), next (unblocked, unassigned), decisions waiting
    uv run scripts/plan.py --all      also blocked items, items taken by others, and threads

Order: the repo (its place in REPOS), then milestone (its GitHub number, the roadmap's order), then issue number:
milestone numbers are per repo and not comparable, so one repo's items are not interleaved with the other's; "blocked
by" links, across repos too, do most of the ordering. Every open issue is an item but
a `thread` (a loose end) or a `decision` (a question I have not decided yet); its other labels are shown with it
(`device`: needs the OP-XY; `device:risky`), and `blocked` stops it. Needs are GitHub "blocked by" dependencies.
An item's name is `<repo>#<number>`, as in `xy-forever#447`, `open-xy#26`.
Uses the `gh` CLI (authenticated); docs/ORCHESTRATION.md says how the queue is worked: an item is taken by its assignee.
"""

import argparse
import json
import subprocess
import sys

REPOS = ['trappar/xy-forever', 'trappar/open-xy']  # the queue's repos, in order; the one place to list them

NOT_SHOWN = {'blocked', 'thread', 'decision'}


def fetch():
    issues = []
    for repo in REPOS:
        out = subprocess.run(
            ['gh', 'api', '--paginate', '--slurp', 'repos/%s/issues?state=open&per_page=100' % repo],
            capture_output=True,
            text=True,
            check=True,
        ).stdout
        for page in json.loads(out):  # --slurp: one array of the pages' arrays
            issues += [dict(issue, repo=repo.split('/')[-1]) for issue in page]
    me = subprocess.run(
        ['gh', 'api', 'user', '--jq', '.login'], capture_output=True, text=True, check=True
    ).stdout.strip()
    return [i for i in issues if 'pull_request' not in i], me


REPO_ORDER = {r.split('/')[-1]: n for n, r in enumerate(REPOS)}


def fields(issue):
    labels = [l['name'] for l in issue.get('labels', [])]
    milestone = issue.get('milestone') or {}
    return dict(
        repo=issue['repo'],
        number=issue['number'],
        title=issue['title'],
        kinds=sorted(l for l in labels if l not in NOT_SHOWN),
        labels=set(labels),
        milestone=milestone.get('number', 10**6),
        mkey=(milestone.get('title') or '-').split('.')[0],
        assignees=[a['login'] for a in issue.get('assignees') or []],
        blocked_by=(issue.get('issue_dependencies_summary') or {}).get('blocked_by', 0),
    )


def line(f, extra=''):
    kind = ','.join(f['kinds'])
    return '%s#%d %s %s%s%s' % (f['repo'], f['number'], f['mkey'], f['title'], ' [%s]' % kind if kind else '', extra)


def queue(issues, me, everything=False):
    """The plan's lines."""
    rows = sorted((fields(i) for i in issues), key=lambda f: (REPO_ORDER[f['repo']], f['milestone'], f['number']))
    items = [f for f in rows if not f['labels'] & {'thread', 'decision'}]
    mine = [f for f in items if me in f['assignees']]
    others = [f for f in items if f not in mine and f['assignees']]
    free = [f for f in items if not f['assignees']]
    ready = [f for f in free if not f['blocked_by'] and 'blocked' not in f['labels']]
    waiting = [f for f in free if f['blocked_by'] or 'blocked' in f['labels']]
    decisions = [f for f in rows if 'decision' in f['labels']]
    threads = [f for f in rows if 'thread' in f['labels']]
    out = []

    def section(title, fs, extra=lambda f: ''):
        out.append('%s (%d)' % (title, len(fs)))
        out.extend('  ' + line(f, extra(f)) for f in fs)

    section('Yours, in progress', mine)
    section('Next: unblocked, unassigned', ready)
    section('Decisions waiting for me', decisions)
    if everything:
        section('Blocked', waiting, lambda f: ' (blocked by %d)' % f['blocked_by'] if f['blocked_by'] else ' (label)')
        section(
            'Taken by others',
            others,
            lambda f: ' ' + ' '.join('@' + a for a in f['assignees']),
        )
        section('Threads (not yet items)', threads)
    else:
        out.append(
            'Not shown: %d blocked, %d taken by others, %d threads (--all)' % (len(waiting), len(others), len(threads))
        )
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--all', action='store_true', help='also blocked items, items taken by others, threads')
    args = ap.parse_args(argv)
    issues, me = fetch()
    print('\n'.join(queue(issues, me, args.all)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
