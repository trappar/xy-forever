"""scripts/plan.py: the work queue from GitHub issues (order, sections), on fixture issues; no network."""

import importlib.util
import json
import unittest
from pathlib import Path
from unittest import mock

SPEC = importlib.util.spec_from_file_location('plan_script', Path(__file__).resolve().parents[1] / 'scripts/plan.py')
Q = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(Q)


def issue(number, title, milestone=None, labels=(), assignees=(), blocked_by=0, repo='xy-forever'):
    return {
        'repo': repo,
        'number': number,
        'title': title,
        'body': '## Acceptance criteria\n- [ ] x',
        'labels': [{'name': l} for l in labels],
        'assignees': [{'login': a} for a in assignees],
        'milestone': {'number': milestone[0], 'title': milestone[1]} if milestone else None,
        'issue_dependencies_summary': {'blocked_by': blocked_by},
    }


M2, M4 = (4, 'M2. File engine'), (6, 'M4. Packages')
ISSUES = [
    issue(11, 'Rename commit', M4, [], blocked_by=1),
    issue(13, 'Fixes', M4, []),
    issue(4, 'Atomic replace', M2, []),
    issue(3, 'Loose ends', M2, ['device'], ['me']),
    issue(2, 'Robustness', M2, [], ['someone']),
    issue(9, 'Probe', M2, ['blocked']),
    issue(56, 'Default of the confirm gate', M4, ['decision']),
    issue(44, 'Suite race', None, ['thread']),
]


class Queue(unittest.TestCase):
    def test_labels_shown_with_the_item(self):
        f = Q.fields(issue(8, 'Writer', M2, ['device:risky', 'device', 'blocked']))
        self.assertEqual(Q.line(f), 'xy-forever#8 M2 Writer [device,device:risky]')

    def test_pages_are_joined_and_pull_requests_dropped(self):
        pages = json.dumps([[issue(1, 'A')], [issue(2, 'B'), dict(issue(3, 'PR'), pull_request={})]])
        other = json.dumps([[issue(1, 'C')]])
        runs = [mock.Mock(stdout=pages), mock.Mock(stdout=other), mock.Mock(stdout='me\n')]
        with mock.patch.object(Q.subprocess, 'run', side_effect=runs) as run:
            issues, me = Q.fetch()
        self.assertIn('--slurp', run.call_args_list[0].args[0])
        self.assertIn('repos/trappar/open-xy/issues?state=open&per_page=100', run.call_args_list[1].args[0])
        self.assertEqual(
            ([(i['repo'], i['number']) for i in issues], me),
            ([('xy-forever', 1), ('xy-forever', 2), ('open-xy', 1)], 'me'),
        )

    def test_both_repos_in_one_queue_by_repo_then_milestone(self):
        items = [issue(1, 'Loader', (1, 'Loader'), repo='open-xy'), issue(26, 'Late', M4), issue(2, 'Early', M2)]
        out = Q.queue(items, 'me')
        self.assertEqual(out[2:5], ['  xy-forever#2 M2 Early', '  xy-forever#26 M4 Late', '  open-xy#1 Loader Loader'])

    def test_sections_and_order(self):
        out = Q.queue(ISSUES, 'me')
        self.assertEqual(
            out,
            [
                'Yours, in progress (1)',
                '  xy-forever#3 M2 Loose ends [device]',
                'Next: unblocked, unassigned (2)',
                '  xy-forever#4 M2 Atomic replace',  # milestone order first, then issue number
                '  xy-forever#13 M4 Fixes',
                'Decisions waiting for me (1)',
                '  xy-forever#56 M4 Default of the confirm gate',
                'Not shown: 2 blocked, 1 taken by others, 1 threads (--all)',
            ],
        )

    def test_all_lists_blocked_others_and_threads(self):
        out = Q.queue(ISSUES, 'me', everything=True)
        self.assertIn('  xy-forever#9 M2 Probe (label)', out)
        self.assertIn('  xy-forever#11 M4 Rename commit (blocked by 1)', out)
        self.assertIn('  xy-forever#2 M2 Robustness @someone', out)
        self.assertIn('  xy-forever#44 - Suite race', out)
        self.assertFalse(any(l.startswith('Not shown') for l in out))


if __name__ == '__main__':
    unittest.main()
