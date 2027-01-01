"""The uninstall leaves the system drive as an OP-XY's that never had XY Forever: the whole of /yaffs2 (paths, kinds,
modes, bytes) compared with the tree before anything was added, from each place an uninstall starts."""

import contextlib
import hashlib
import io
import unittest

import pytest
from sim_base import UNAVAILABLE, profile_for, stock
from test_sim_adopt import OFFICIAL
from test_sim_device_uninstall import SOURCE_BUILT, SOURCE_EXTRAS, STOCK, UninstallBase
from test_xyf import assemble

from xy_forever import usb_proto_ids as ids
from xyf_dev.host import xyf_host

STOCK_FILES = {  # an untouched OP-XY's system drive, beside content/ and upgrade/
    'firmware.version': b'1.2.1+0\n',
    'user/init_complete': b'',
    'user/op1.json': b'{"midi": 1}',
    'user/tunings/own.json': b'{}',
    'user/patterns/own.cfg': b'an owner file',
    'upgrade/progress.log': b'\0\0',
}
MODS = {  # what Open-XY and its mods write there
    'open-xy/settings.json': b'{"enabled": ["kiln"]}',
    'open-xy/modules/kiln.xymod': b'mod',
    'open-xy/logs/status-a.json': b'{}',
    'user/tiltmic.cfg': b'1',
    'user/hocket.g0': b'\1',
    'user/hocket.g1': b'\2',
    'logs/log_2026-12-25_10.00.00_1.txt': b'xycrash: CRASH on A\n',
    'layout.json': b'{\n  "format": "opxy-layout/1",\n  "profile": "opxy-1.2.1",\n  "machines": {}\n}\n',  # open-xy.com's
    'build.json': b'{\n  "format": "opxy-kit-build/1",\n  "version": "0.0.8",\n  "files": {}\n}\n',
}


def tree(root):
    """{path: (kind, mode, links, SHA-256)} of everything under root."""
    found = {}
    for path in root.rglob('*'):
        stat = path.lstat()
        plain = path.is_file() and not path.is_symlink()
        found[path.relative_to(root).as_posix()] = (
            'link' if path.is_symlink() else 'file' if plain else 'folder',
            oct(stat.st_mode & 0o777),
            stat.st_nlink if plain else 0,
            hashlib.sha256(path.read_bytes()).hexdigest() if plain else '',
        )
    return found


def write(root, files):
    for path, data in files.items():
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_bytes(data)


class Tree(UninstallBase):
    """Each class's tests start from one OP-XY: stock, then XY Forever over an Open-XY build with its own content."""

    content = {**OFFICIAL, 'op1_factory.json': STOCK}
    factory: dict = {}  # tree() before anything was added

    def seed(self, root):
        write(root, {**{'content/' + path: data for path, data in self.content.items()}, **STOCK_FILES})
        (root / 'logs').mkdir()
        (root / 'tmp').mkdir()
        type(self).factory = tree(root)
        write(root, {'bootloader.dev': b'', 'os.ldr': b'installer'})
        self.other_os(root)

    def other_os(self, root):
        image = assemble(stock(), profile_for(stock()), (b'OPEN 0.0.6-1.2.1\0' + bytes(12288))[:12288])
        write(root, {'previous-os.ldr': image, **{'content/' + path: data for path, data in SOURCE_EXTRAS.items()}})
        (root / 'content/op1_factory.json').write_bytes(SOURCE_BUILT)

    def setUp(self):
        super().setUp()
        write(self.root, MODS)
        # XY Forever's own folder: one of several pages, folders among its files
        write(self.root, {'xy-forever/saved/%03d-%s' % (n, 'x' * 60): b'' for n in range(100)})
        write(self.root, {'xy-forever/saved/%03d-in/%d' % (n, k): b'' for n in (7, 50, 99) for k in range(3)})
        (self.root / 'content/dlc').mkdir(exist_ok=True)
        (self.root / 'content/display/left').mkdir(parents=True, exist_ok=True)  # a mod's folder, empty

    def as_untouched(self):
        self.uninstalled()
        self.wait(lambda: not self.sim.status()['rw_open'], 'the drive closed')
        left = tree(self.root)
        self.assertEqual(
            {p: left.get(p) for p in left.keys() | self.factory.keys() if left.get(p) != self.factory.get(p)}, {}
        )


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Untouched(Tree):
    @pytest.mark.gate
    def test_from_the_menu(self):
        self.uninstall_page()
        self.hold_m2()
        self.wait(lambda: self.lines('menu: usb line: Removing XY Forever files'), 'the clean-up')
        self.sim.set('a_slow_ms', 10)  # so the screen shows each file go
        self.as_untouched()
        counts = [(done, total) for step, _, done, total, _ in self.bar_frames() if step == 5 and total > 1]
        self.assertGreater(counts[0][1], 109)
        self.assertEqual({total for _, total in counts}, {counts[0][1]})
        self.assertGreaterEqual(counts[-1][0], counts[-1][1] - 2)  # as many counted as removed

    @pytest.mark.gate
    def test_from_a_client(self):
        """boot.restore_status, then boot.uninstall_start with its token, as the website sends them."""
        os_, content, target, token, _ = self.preview(2)
        self.assertEqual((os_, content, target), (1, 1, 1))
        self.start_job(token)
        self.as_untouched()

    @pytest.mark.gate
    def test_from_xyf_host(self):
        self.dev.t.close()
        self.dev = None
        before = tree(self.root)
        code, text = self.command('uninstall')
        self.assertEqual(code, 0, text)
        self.assertIn('DRY RUN', text)
        after = tree(self.root)
        changed = {p for p in before if after.get(p) != before[p]}
        self.assertEqual({p for p in changed if not p.startswith('xy-forever/')}, set())
        code, text = self.command('uninstall', '--yes-uninstall')
        self.assertEqual(code, 0, text)
        self.assertIn('Restores: OP-XY 1.2.1 and all its factory files.', text)
        self.assertIn('Uninstalled. The OP-XY restarts into OP-XY 1.2.1.', text)
        self.as_untouched()

    def command(self, *argv):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = xyf_host.main(['--sim', self.sim.address, *argv])
        return code, out.getvalue()

    @pytest.mark.gate
    def test_a_cut_before_the_marker_goes_keeps_stock_and_the_dev_menu(self):
        """The clean-up fails after the boot write: stock 1.2.1 is in the boot partition, the way back is there."""
        self.start_job(self.preview()[3])
        self.wait(lambda: self.lines('menu: usb line: Removing XY Forever files'), 'the clean-up')
        self.sim.set('a_slow_ms', 20)  # a look (every 20 ms) meets each change
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the files removed')
        self.sim.set('cut_after', 1)
        self.wait(lambda: self.sim.status()['cuts'] == 1, 'the cut')
        self.assertEqual(self.sim.control('partition')['sha256'], hashlib.sha256(self.image).hexdigest())
        self.assertTrue((self.root / 'bootloader.dev').exists())


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Partial(Tree):
    """Without the complete factory set: stock 1.2.1 over edited files. The dev-menu marker stays."""

    @pytest.mark.gate
    def test_the_marker_stays_and_no_host_can_remove_it(self):
        live = self.root / 'content/display/synth.svg'
        live.unlink()
        (self.root / 'xy-forever/blobs' / hashlib.sha256(OFFICIAL['display/synth.svg']).hexdigest()).unlink()
        live.write_bytes(b'owner edit')
        own = {'layout.json': b'{"format": "mine"}', 'build.json': b''}  # another tool's: not Open-XY's formats
        write(self.root, own)
        self.assertNotEqual(self.dev.change(ids.DELETE_FILE, '/yaffs2/bootloader.dev')[0], ids.S_OK)
        found = self.preview()
        self.assertEqual(found[:3], [1, 0, 1])
        self.start_job(found[3])
        self.uninstalled(content=False)
        self.assertTrue((self.root / 'bootloader.dev').exists())
        self.assertEqual({name: (self.root / name).read_bytes() for name in own}, own)
