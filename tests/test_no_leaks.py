"""No personal data in tracked files.

Scans every file `git ls-files` lists (binaries skipped) and fails, naming file:line, on:

- email addresses, except EMAILS_OK (generic), any address at an example domain and Open-XY's `<song>@players.oxy` files;
- home paths `/Users/<name>`, `/home/<name>`, `C:\\Users\\<name>` (placeholders such as `/Users/<you>/`,
  `~/` and `/Users/Shared` are fine);
- the maintainer's evidence: `xy-forever/{sessions,analysis,reports}/<name>` for a concrete <name> other than
  the folders the tools themselves own (TOOL_FOLDERS; `<date>-...` placeholders are fine), and `keys/<file>`
  other than the key files the code reads (KEY_FILES);
- key-shaped hex: a run of exactly 32 or 64 hex digits, unless it is a known pin (every run in PIN_FILES and
  in protocol/v1.json's "golden" and "streams" vectors), the line labels it (DIGEST_LABEL: SHA-256, CRC, digest, hash,
  vector, ...; a run labelled on one line is known on every line), or the line carries the marker `leak-ok`;
- the private regexes in the gitignored xyf.local.json, key "leak_patterns" (a list of regexes: your name,
  emails, hostnames), so they never have to be written into the repository (see `scripts/dev/setup.py doctor`).

A line ending in a `leak-ok` comment is exempt from every rule; use it only with a reason on the same line.
"""

import json
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import pytest

from xyf_dev import paths

ROOT = Path(__file__).resolve().parents[1]

MARKER = 'leak-ok'
EMAIL = re.compile(r'[A-Za-z0-9._%+-]+@([A-Za-z0-9-]+\.)+[A-Za-z]{2,}')
EMAILS_OK = {
    'noreply@anthropic.com',  # commit attribution
    'git@github.com',  # GitHub's SSH clone user
}
EXAMPLE_DOMAINS = re.compile(r'@(.+\.)?example\.(com|org|net)$', re.I)
PLAYERS_PART = re.compile(r'@players\.o?xy$')  # a file name (docs/hardware/fat32.md); neither ending is a domain
HOME = re.compile(r'(?:/Users|/home)/(?!<|Shared\b)[A-Za-z0-9._-]+|[A-Za-z]:\\+Users\\+(?!<)[A-Za-z0-9._-]+')
EVIDENCE = re.compile(r'xy-forever/(sessions|analysis|reports)/([^\s/`\'"<>)]+)')
TOOL_FOLDERS = {
    'simulator',  # xyf_dev/sim.py's state and stock image
    'neutral',  # scripts/dev/neutral.py's worktrees
    'bootloader-121-listing',
}  # paths.LISTING_121, the scripts/re/ tools' input
KEY_FILE = re.compile(r'\bkeys/([A-Za-z0-9._-]+\.[A-Za-z0-9]+)')
KEY_FILES = {'opxy-update-keys.json', 'opxy-tfw-public-key.json'}  # read by tfw_extract, xyf_package, sim
HEX = re.compile(r'(?<![0-9A-Fa-f])(?:[0-9A-Fa-f]{64}|[0-9A-Fa-f]{32})(?![0-9A-Fa-f])')
DIGEST_LABEL = re.compile(r'sha-?(1|256|512)|crc|digest|hash|vector|checksum|md5', re.I)
PIN_FILES = ('pins/stock.json', 'pins/toolchains.json')


def tracked_texts(root=ROOT):
    """{relative path: text} of every tracked file that decodes as UTF-8 and has no NUL byte."""
    names = subprocess.run(['git', 'ls-files', '-z'], cwd=root, capture_output=True, check=True).stdout
    out = {}
    for name in filter(None, names.decode().split('\0')):
        try:
            data = (Path(root) / name).read_bytes()
        except OSError:  # deleted in the working tree
            continue
        if b'\0' in data:
            continue
        try:
            out[name] = data.decode('utf-8')
        except UnicodeDecodeError:
            continue
    return out


HEX_RUN = bytes.maketrans(b'0123456789abcdefABCDEF', b'0' * 22)


def suspects(lines, private):
    """The lines that can break a rule or carry a known run: what every match has in it, looked for in all of them at
    once. Nearly no line has any, and the patterns themselves are dear."""
    text = ''.join(line + '\n' for line in lines).encode()
    found = {line for p in private for line in lines if p.search(line)}
    for needle, where in (
        *((n, text) for n in (b'@', b'Users', b'/home', b'xy-forever/', b'keys/')),
        (b'0' * 32, text.translate(HEX_RUN)),
    ):
        at = where.find(needle)
        while at >= 0:
            end = text.index(b'\n', at)
            found.add(text[text.rfind(b'\n', 0, at) + 1 : end].decode())
            at = where.find(needle, end)
    return found


def known_hex(texts, lines):
    """Pins and vectors (lower case): every run in PIN_FILES and v1.json's golden and stream vectors, and every run
    on a line that labels it as a digest."""
    known = set()
    for name in PIN_FILES:
        known.update(HEX.findall(texts.get(name, '')))
    if 'protocol/v1.json' in texts:
        spec = json.loads(texts['protocol/v1.json'])
        known.update(HEX.findall(json.dumps([spec.get('golden'), spec.get('streams')])))
    for line in lines:
        if (runs := HEX.findall(line)) and DIGEST_LABEL.search(line):
            known.update(runs)
    return {h.lower() for h in known}


def line_leaks(line, known, private):
    """[(rule, match)] of one line. The plain substrings are in every match of the pattern behind them: far cheaper than
    the pattern, on lines that nearly all have none."""
    if MARKER in line:
        return []
    found = []
    if '@' in line:
        found += [
            ('email', m.group(0))
            for m in EMAIL.finditer(line)
            if m.group(0) not in EMAILS_OK
            and not EXAMPLE_DOMAINS.search(m.group(0))
            and not PLAYERS_PART.search(m.group(0))
        ]
    if 'Users' in line or '/home' in line:
        found += [('home path', m.group(0)) for m in HOME.finditer(line)]
    if 'xy-forever/' in line:
        found += [('evidence path', m.group(0)) for m in EVIDENCE.finditer(line) if m.group(2) not in TOOL_FOLDERS]
    if 'keys/' in line:
        found += [('key file', m.group(0)) for m in KEY_FILE.finditer(line) if m.group(1) not in KEY_FILES]
    found += [('key-shaped hex', h) for h in HEX.findall(line) if h.lower() not in known]
    return found + [('private pattern', m.group(0)) for p in private for m in p.finditer(line)]


def find_leaks(texts, private_patterns=()):
    """['file:line: rule: match'] for every hit. Each different line is looked at once."""
    split = {name: text.splitlines() for name, text in texts.items()}
    lines = set().union(*split.values())
    private = [re.compile(p) for p in private_patterns]
    lines = suspects(lines, private)
    known = known_hex(texts, lines)
    leaks = {line: found for line in lines if (found := line_leaks(line, known, private))}
    return [
        '%s:%d: %s: %s' % (name, number, rule, match)
        for name in sorted(split)
        for number, line in enumerate(split[name], 1)
        if line in leaks
        for rule, match in leaks[line]
    ]


@pytest.mark.gate
class NoLeaksTest(unittest.TestCase):
    def test_tracked_files_have_no_personal_data(self):
        try:
            texts = tracked_texts()
        except OSError, subprocess.CalledProcessError:
            self.skipTest('not a git checkout')
        self.assertGreater(len(texts), 100)
        hits = find_leaks(texts, paths.leak_patterns())
        self.assertEqual(hits, [], '\n'.join(hits))

    def test_rules(self):
        base = {'pins/stock.json': '{"os": "%s"}\n' % ('ab' * 32), 'protocol/v1.json': '{"golden": []}\n'}
        clean = [
            'commit trailer Co-Authored-By: Claude <noreply@anthropic.com>',
            'mail dev@example.com or ops@lists.example.org',
            'home: /Users/<you>/private, ~/private, /Users/Shared/x, C:\\Users\\<you>\\x',
            'evidence: ../private/xy-forever/sessions/<date>-device-pass-<n>/ and sessions/simulator/',
            'listing: private/xy-forever/analysis/bootloader-121-listing/FINDINGS.md',
            'keys: ../private/keys/opxy-update-keys.json; B = screen/keys/USB/PSoC',
            'pin: ' + 'ab' * 32,
            'SHA-256 `' + 'cd' * 32 + '`',
            'needs_os=' + 'cd' * 32,  # labelled on the line above
            'git commit ' + 'e' * 40,  # 40 hex: a commit, not key-shaped
            'secret = "%s"  # leak-ok: synthetic test key' % ('5a' * 16),
        ]
        self.assertEqual(find_leaks(dict(base, **{'a.txt': '\n'.join(clean)})), [])
        dirty = [  # planted inputs, each line marked for the scan
            ('someone@gmail.com', 'email'),  # leak-ok
            ('/Users/someone/x', 'home path'),  # leak-ok
            ('/home/someone/x', 'home path'),  # leak-ok
            ('C:\\Users\\someone\\x', 'home path'),  # leak-ok
            ('private/xy-forever/sessions/2026-11-16-audit/AUDIT.md', 'evidence path'),  # leak-ok
            ('private/xy-forever/analysis/xy-forever-usb-001', 'evidence path'),  # leak-ok
            ('private/xy-forever/reports/test-031/', 'evidence path'),  # leak-ok
            ('private/keys/other-key.json', 'key file'),  # leak-ok
            ('key = ' + '0123456789abcdef' * 2, 'key-shaped hex'),
            ('key = ' + '0123456789ABCDEF' * 4, 'key-shaped hex'),
            ('signed by Jane Q. Hacker', 'private pattern'),
        ]
        for line, rule in dirty:
            with self.subTest(line):
                hits = find_leaks(dict(base, **{'a.txt': 'ok\n' + line + '\n'}), [r'Jane Q\.? Hacker'])
                self.assertEqual(len(hits), 1, hits)
                self.assertTrue(hits[0].startswith('a.txt:2: %s: ' % rule), hits)

    def test_leak_patterns_come_from_the_local_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / 'xyf.local.json'
            self.assertEqual(paths.leak_patterns(config), [])
            config.write_text(json.dumps({'private': tmp, 'leak_patterns': ['Jane Q\\.? Hacker', 'jqh@']}))
            self.assertEqual(paths.leak_patterns(config), ['Jane Q\\.? Hacker', 'jqh@'])
            hits = find_leaks({'a.txt': 'by Jane Q Hacker\n'}, paths.leak_patterns(config))
            self.assertEqual(hits, ['a.txt:1: private pattern: Jane Q Hacker'])
            config.write_text(json.dumps({'leak_patterns': 'Jane'}))
            with self.assertRaises(ValueError):
                paths.leak_patterns(config)


if __name__ == '__main__':
    unittest.main()
