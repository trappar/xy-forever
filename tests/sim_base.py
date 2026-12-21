"""Shared fixtures of the simulator tests: a synthetic stock image and the Open-XY profile of it, the official catalog
and content list, Base (one simulator per test over a copy of the class's seed, B's menu catalog, its jobs) and Menu
(the menu's log and keys, the saved configuration and the fingerprint)."""

import hashlib
import random
import re
import shutil
import struct
import time
from pathlib import Path

from test_ldr import image
from test_sim_pack_import import OTP

from xy_forever import bounds, native_json
from xy_forever import device_jobs as jobs
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xyf_dev import sim
from xyf_dev.host import census
from xyf_dev.host import xyf_host as host

UNAVAILABLE = sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent')
TMP = 'xy-forever/tmp'
LIB = 'xy-forever/firmware'
CONFIG = 'xy-forever/config.json'
CONFIG_OLD = CONFIG + '.old'
MARK = 'xy-forever/converged.json'

# -- the synthetic stock image and its Open-XY profile ----------------------------------------------------------------
BASE = 0x8D2D0380
TEXT = 0x8D000000
TEXT_AT = 112  # file offset of the text record's payload (see stock())
ENTRY = 0x11A00000
CATALOG = (
    b'{\n  "engine_types": [\n    {"type": "e1"}\n  ],\n  "fx_types": [\n    {"type": "f1", "id": 1}\n  ],\n'
    b'  "seq_types": [\n    {"type": "s1", "id": 5}\n  ]\n}\n'
)
INSERTS = dict(
    zip(('engine_types', 'fx_types', 'seq_types'), [m.start() + 1 for m in re.finditer(rb'\}\n  \]', CATALOG)])
)
IDENTITIES = dict(
    engines=256,
    engine_none=33,
    stock_engines=[2, 3],
    pages=256,
    page_none=81,
    sample_pages=[2, 7],
    effects=[1, 5, 8],
    effect_page=2,
    players=[6, 7],
)
# The firmware's official content list (content.sha256 form, paths relative to content/), synthetic.
OFFICIAL = ['display/adsr.svg', 'op1_factory.json', 'presets/bass/alloy.json', 'samples/kick/one.wav']


def official_text(paths_):
    return ''.join('%s  %s\n' % (hashlib.sha256(p.encode()).hexdigest(), p) for p in paths_)


def stock():
    rng = random.Random(54)
    return image(
        [
            (4, ENTRY, 64, 0, rng.randbytes(64)),
            (4, TEXT, 256, 0, rng.randbytes(256)),
            (0x104, 0x8D100000, 0x500000, 0, b''),
        ],
        entry=ENTRY,
    )


def profile_for(data, text_at=TEXT, fill=(0x8D100000, 0x500000), base=BASE):
    """Open-XY's profile of the stock image data (profiles/<id>.json): an edit of every kind in its text record."""

    def at(offset, length):
        return data[TEXT_AT + offset : TEXT_AT + offset + length].hex()

    def edit(kind, offset, length, **fields):
        return dict(
            kind=kind,
            name=kind,
            address='0x%08x' % (text_at + offset),
            file_offset='0x%x' % (TEXT_AT + offset),
            length=length,
            before=at(offset, length),
            **fields,
        )

    patches = [
        edit('heap', 0x00, 8, after='01da200100000000'),
        edit('table', 0x10, 4, after='00112233'),
        edit('text', 0x20, 2, after='0100', service='drums'),
        edit('startup', 0x30, 10, symbol='sdk_start'),
        edit('hook', 0x40, 4, symbol='sdk_ext_event', call=True, service='extensions', events=['x']),
        edit('hook', 0x50, 6, symbol='sdk_start', call=False),
        edit('hook', 0x60, 8, symbol='sdk_start', call=False, profiling=False),
        edit('hook', 0x70, 12, symbol='sdk_ext_event', call=True, service='master_filter'),
    ]
    return dict(
        schema=1,
        id='opxy-test',
        stock_sha256=hashlib.sha256(data).hexdigest(),
        stock_bytes=len(data),
        stock_records=5,
        stock_catalog_sha256=hashlib.sha256(CATALOG).hexdigest(),
        stock_catalog_inserts=INSERTS,
        module_base=base,
        reserved_bytes=0x200000,
        table_bytes=0x4000,
        heap_fill_base=fill[0],
        heap_fill_bytes=fill[1],
        identities=IDENTITIES,
        services={'extensions': ['extension'], 'master_filter': ['master_filter'], 'drums': ['drum']},
        patches=patches,
    )


def tree(folder):
    folder = Path(folder)
    return (
        {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob('*') if p.is_file()}
        if folder.exists()
        else {}
    )


def mark_text(root, default):
    """The fingerprint of the first present configuration record and the default it converged to."""
    paths = (root / name for name in (CONFIG, CONFIG_OLD))
    record = next((p.read_bytes() for p in paths if p.exists()), b'')
    fields = {'inputs': hashlib.sha256(record).hexdigest(), 'default': default}
    return native_json.record(native_json.CONVERGED_SCHEMA, fields).decode()


class Base:
    """One simulator per test over a copy of the class's seed (seed_base: the base entry, the catalog)."""

    base = None

    @classmethod
    def seed_base(cls, stock_bytes, catalog, official_text_):
        cls.seeded = sim.seed(cls.work / 'seed')
        entry = cls.seeded / LIB / cls.base
        entry.mkdir(parents=True, exist_ok=True)
        (entry / 'os.ldr').write_bytes(stock_bytes)
        (entry / 'manifest.json').write_bytes(sim.manifest_document(stock_bytes, 'Base', '1.2.1'))
        (entry / 'content.sha256').write_text(official_text_)
        (cls.seeded / 'content/op1_factory.json').write_bytes(catalog)
        cls.runs = 0

    def setUp(self):
        type(self).runs += 1
        self.dir = self.work / ('run-%d' % self.runs)
        self.root = self.dir / 'yaffs2'
        sim.copy_seed(self.seeded, self.root)
        if getattr(self, 'settings_text', None):  # settings.json for this test
            (self.root / 'xy-forever/settings.json').write_bytes(self.settings_text)
        if getattr(self, 'prepare', None):  # the device as this test finds it at power-on
            self.prepare(self.root)
        self.sim = sim.Simulator(self.root, self.dir / 'bootpart.bin', otp=OTP, log=self.dir / 'log.txt').start()
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)
        self.sim.wait_storage(self.dev)

    def tearDown(self):
        self.dev.t.close()
        self.sim.stop()
        shutil.rmtree(self.dir, ignore_errors=True)

    # -- jobs ------------------------------------------------------------------------------------
    def status(self, job=0):
        code, f = jobs.job_status(self.dev, job)
        self.assertEqual(code, 0)
        return f

    def finished(self, job, timeout=bounds.WAIT_S, served=True):
        deadline = time.monotonic() + timeout
        while True:
            f = self.status(job)
            if f['phase'] in (jobs.DONE, jobs.FAILED, jobs.CANCELLED):
                if served:  # the window closed
                    self.assertIn(jobs.served(self.dev, out=lambda line: None), (0, ids.S_NOT_FOUND))
                return f
            self.assertLess(time.monotonic(), deadline, 'job %d did not end: %s' % (job, f))
            self.sim.advance(20)

    def entry(self, name):
        return self.root / LIB / name

    def catalog(self):
        """B's menu catalog (as the device pass reads it: PEEK of its buffer)."""
        data = b''
        while len(data) < 2048:
            code, body = self.dev.call(P.PEEK, struct.pack('<II', census.CATALOG_ADDRESS + len(data), 1024))
            self.assertEqual((code, len(body)), (0, 1028))
            data += body[4:]  # after the address word
        found = census.catalog(data)
        self.assertIsNotNone(found)
        return found

    def listed(self, name):
        """The catalog item of library entry name, or None."""
        items = [i for i in self.catalog()['items'] if i['id'] == name]
        return items[0] if items else None

    def leftovers(self):
        tmp = self.root / TMP
        return sorted(p.name for p in tmp.iterdir()) if tmp.exists() else []


# -- the menu: keys and its log ---------------------------------------------------------------------------------------
PLAY, STOP, SHIFT = 51, 52, 55
M1, M4, CLICK1 = 6, 9, 10  # #187: back, boot, knob 1's push
TURN_BACK, TURN_ON = 56, 57  # diag.key: knob 1 turned one row (injected only); knob n: + 2 (n - 1)
CONTENT_ROW = 1  # home's rows from the top: firmware, content (menu MainItem)


class Menu(Base):
    """Base, and the menu driven by injected keys and read from the simulator's log."""

    def key(self, key, pressed):
        self.assertEqual(self.dev.call(P.KEY, struct.pack('<II', key, pressed))[0], 0)

    def press(self, key):
        self.key(key, 1)
        self.key(key, 0)

    def lines(self, marker):
        log = (self.dir / 'log.txt').read_text(errors='replace') if (self.dir / 'log.txt').exists() else ''
        return [line[line.find(marker) + len(marker) :] for line in log.splitlines() if marker in line]

    def progress(self):
        """Every "progress:" line so far (the progress screen's full redraws: a boot plan), as dicts (note= is the rest
        of the line)."""
        out = []
        for line in self.lines('progress: job='):
            head, _, note = ('job=' + line).partition(' note=')
            title = head.partition(' title=')[2]
            fields = dict(f.split('=', 1) for f in head.partition(' title=')[0].split(' '))
            fields = {k: int(v) for k, v in fields.items()}
            fields.update(title=title, note=note)
            out.append(fields)
        return out

    def home_row(self, row):
        """#187: knob 1 to home's row `row` (from the top) and its push: into that row's page."""
        for _ in range(5):
            self.press(TURN_BACK)
        for _ in range(row):
            self.press(TURN_ON)
        self.press(CLICK1)

    def wait_log(self, cond, what, timeout=bounds.WAIT_S):
        deadline = time.monotonic() + timeout
        while not cond():
            self.assertLess(time.monotonic(), deadline, what)
            self.sim.advance(20)

    def home(self):
        rows = self.lines('menu: home row: ')
        return rows[-1] if rows else ''

    def config(self):
        """The saved configuration record's text view as a dict, None without one."""
        for name in (CONFIG, CONFIG_OLD):
            path = self.root / name
            if path.exists():
                data = native_json.config_text(path.read_bytes())
                return dict(line.split('=', 1) for line in data.decode().splitlines() if '=' in line)
        return None

    def snapshot(self):
        return {
            p.relative_to(self.root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in self.root.rglob('*')
            if p.is_file()
        }

    def cont(self):
        """m4 on home (#187): it converges to what is saved and boots."""
        self.mark = len(self.lines('menu: boots the default ')), len(self.lines('menu: save failed: '))
        self.key(M4, 1)  # it boots: no release reaches B

    def booted(self, timeout=bounds.WAIT_S):
        """The menu booted the default: its id; both processors in the OS."""
        seen, failures = self.mark  # counted before the key (cont)
        self.wait_log(
            lambda: (
                len(self.lines('menu: boots the default ')) > seen or len(self.lines('menu: save failed: ')) > failures
            ),
            'boot',
            timeout,
        )
        self.assertEqual(self.lines('menu: save failed: ')[failures:], [])
        entry = self.lines('menu: boots the default ')[-1]
        self.wait_log(lambda: self.sim.status()['a'] == 'os' and self.sim.status()['b'] == 'os', 'the OS')
        return entry

    def reconnect(self):
        self.dev.t.close()
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)

    def menu_again(self):
        """A power cycle with PLAY: the menu, USB on."""
        rows = len(self.lines('menu: home row: '))  # rows of earlier boots do not count
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.reconnect()
        self.assertEqual(self.dev.hello()[0], 0)
        self.wait_log(lambda: len(self.lines('menu: home row: ')) > rows, 'the home row')
        self.sim.settle()  # its start-up work done, as a host finds it
