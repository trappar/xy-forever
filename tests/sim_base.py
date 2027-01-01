"""Shared fixtures of the simulator tests: Driver (the waits, the menu's keys, the simulator's log), a synthetic stock
image and the Open-XY profile of it, the official catalog and content list, and Base (one simulator per test over a copy of the
class's seed, B's menu catalog, its jobs)."""

import hashlib
import random
import re
import shutil
import struct
from pathlib import Path

from test_ldr import image
from test_tfw import KEY
from test_tfw_os import PUBLIC_KEY

from xy_forever import device_jobs as jobs
from xy_forever import native_json, package_records
from xy_forever import usb_proto as P
from xy_forever import usb_proto_ids as ids
from xyf_dev import sim
from xyf_dev.host import census
from xyf_dev.host import xyf_host as host

UNAVAILABLE = sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent')
OTP = bytes((9, 56)) + PUBLIC_KEY + bytes((3, 16)) + KEY[:16] + bytes((4, 16)) + KEY[16:]  # the keys A and B read
TMP = 'xy-forever/tmp'
LIB = 'xy-forever/firmware'
CONFIG = 'xy-forever/config.json'
CONFIG_OLD = CONFIG + '.old'
MARK = 'xy-forever/converged.json'
STOP = 52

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


def mark_text(root, default, os_version='1.2.1+0'):
    """The fingerprint of the first present configuration record and the default (its OS version) it converged to."""
    paths = (root / name for name in (CONFIG, CONFIG_OLD))
    record = next((p.read_bytes() for p in paths if p.exists()), b'')
    fields = {'inputs': hashlib.sha256(record).hexdigest(), 'default': default, 'os_version': os_version}
    return native_json.record(native_json.CONVERGED_SCHEMA, fields).decode()


def relabel_firmware(entry, name, version, kind, *, loader=None):
    """Change only the seed entry's identity. Its unchanged os.ldr already has size and digests in the record."""
    manifest = entry / 'manifest.json'
    fields = package_records.values(manifest.read_bytes())
    fields.update(name=name, version=version or None, kind=kind, loader=loader)
    manifest.write_bytes(package_records.document(fields))


def add_firmware(entry, name, version, kind):
    """An independent stand-in with just os.ldr and manifest.json, without the default entry's content list."""
    sim.copy_seed(entry.parent / 'opxy-121-stock', entry)
    relabel_firmware(entry, name, version, kind)


class Driver:
    """What the simulator tests share, over self.sim, self.dev and self.connect() (a new connection, returned)."""

    def log(self):
        """The simulator's log so far, in lines: only what came since the last call is read."""
        machine, read, lines = getattr(self, '_log', (None, 0, []))
        if machine is not self.sim:
            read, lines = 0, []
        with open(self.sim.log, 'rb') as file:
            file.seek(read)
            new = file.read()
        whole = new[: new.rfind(b'\n') + 1]
        lines += whole.decode(errors='replace').splitlines()
        self._log = self.sim, read + len(whole), lines
        return lines + new[len(whole) :].decode(errors='replace').splitlines()

    def lines(self, marker):
        """What follows marker in each line of the simulator's log that has it."""
        return [line.split(marker, 1)[1] for line in self.log() if marker in line]

    def until(self, cond, what, most=50):
        """cond()'s value once true, looked at every `most` ms of device time."""
        return self.sim.until(cond, what, most=most)

    def held(self, request):
        """request() with the clock held: a read that finds no reply yet moves device time by 1 ms steps until B wrote
        one, so the reply comes at the same device time however slowly the host reads."""
        port, read = self.dev.t, self.dev.t.read

        def stepped(timeout):
            data = read(0)
            if not data:
                self.sim.advance_to_reply(100, port.received)
                data = read(0)
            if not data:  # (100 ms without one, or B has not taken this connection yet)
                self.sim.advance(1)
            return data

        port.read = stepped
        try:
            return request()
        finally:
            del port.read

    def taken(self, send):
        """send()'s status, sent again while the device answers busy."""
        return self.sim.until(lambda: [c for c in (send(),) if c != ids.S_BUSY], 'no longer busy', most=50)[0]

    def converge(self):
        """menu.converge mode 1, as PLAY on the menu's first row."""
        self.assertEqual(self.taken(lambda: jobs.converge(self.dev, 1)[0]), ids.S_OK)

    def pick(self, entry, prepare=0):
        """The startup firmware picked over USB: its status."""
        return self.dev.call(ids.STARTUP, struct.pack('<II', 1, prepare) + entry.encode() + b'\0')[0]

    def written(self, want):
        """config.json's base, once the device wrote it (its quiet moment)."""
        path = self.root / CONFIG
        base = lambda: path.exists() and native_json.config_read(path.read_bytes())['desired']['base']
        self.until(lambda: base() == want, 'base %s written' % want, 100)

    def os_runs(self):
        self.until(lambda: set(map(self.sim.status().get, 'ab')) == {'os'}, 'both processors in the OS')

    def key(self, key, pressed):
        self.assertEqual(self.dev.call(P.KEY, struct.pack('<II', key, pressed))[0], 0)

    def press(self, *keys):
        for key in keys:
            self.key(key, 1)
            self.key(key, 0)

    def reconnect(self, **connect):
        """After a restart: listening again, a new connection."""
        self.sim.wait_listening(30.0)
        self.dev = self.connect(**connect)

    def power_play(self, **connect):
        """A power cycle holding PLAY: the menu, connected."""
        self.sim.control('power play')
        self.reconnect(**connect)

    def menu_again(self, **connect):
        """power_play, then the menu's start-up work done, as a host finds it."""
        self.power_play(**connect)
        self.sim.settle()

    def replace_disk(self, seeded):
        """The running simulator's disk, now a copy of seeded. Moved away whole before it is deleted: the menu may still
        be writing its log."""
        old = self.root.with_name(self.root.name + '-old')
        self.root.rename(old)
        sim.copy_seed(seeded, self.root)
        shutil.rmtree(old)


class Base(Driver):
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
        self.dev = None
        self.dev = self.connect()
        self.sim.wait_storage(self.dev)

    def connect(self):
        if self.dev:
            self.dev.t.close()
        dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(dev.hello()[0], 0)
        return dev

    def tearDown(self):
        self.dev.t.close()
        self.sim.stop()
        shutil.rmtree(self.dir, ignore_errors=True)

    # -- jobs ------------------------------------------------------------------------------------
    def status(self, job=0):
        code, f = jobs.job_status(self.dev, job)
        self.assertEqual(code, 0)
        return f

    def finished(self, job):
        def ended():
            f = self.status(job)
            return f['phase'] in (jobs.DONE, jobs.FAILED, jobs.CANCELLED) and f

        f = self.until(ended, 'the end of job %d' % job)
        self.assertIn(jobs.served(self.dev, out=lambda line: None), (0, ids.S_NOT_FOUND))  # the window closed
        return f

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
