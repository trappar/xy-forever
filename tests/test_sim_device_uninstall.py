"""Confirmed device and web uninstall through the shipping B writer using the actual 1.2.1 image."""

import hashlib
import json
import os
import shutil
import struct
import unittest
import zlib
from unittest.mock import patch

import pytest
import test_sim_pack_import as packs
import test_sim_stock_recovery as recovery
from conftest import verified_build
from sim_base import UNAVAILABLE, profile_for, stock
from test_sim_adopt import KEPT, OFFICIAL, AdoptBase, seeder
from test_sim_content_set import ENV, official_env
from test_sim_firmware_import import FACTORY, firmware
from test_sim_pack_import import OTP
from test_xyf import assemble
from test_xyf_stage2_service import stage2_file

from xy_forever import device_jobs, native_json
from xy_forever import usb_proto_ids as ids
from xyf_dev import sim
from xyf_dev.build import xyf_build

M1, M2, M4, KNOB1, KNOB2, STOP = 6, 7, 9, 10, 11, 52  # menu Key: m1, m2, m4, knobs 1 and 2's push, STOP
UNINSTALL_PAGE = 10  # menu Screen::uninstall
# Shaped as OS 1.2.1's catalog: only lists, each `]` on a line of its own, indented with spaces or a tab.
STOCK = (
    b'{\n    "filter_types": [\n        {\n            "type": "lp",\n            "id": 9\n        }\n    ],\n'
    b'\t"fx_types": [\n        {\n            "type": "f1",\n            "id": 1\n        }\n    ],\n'
    b'\t"lfo_types": [\n\t\t{\n\t\t\t"type": "l1"\n\t\t}\n\t],\n'
    b'    "seq_types": [\n        {"type": "s1", "id": 5}\n    ],\n'
    b'\t"engine_types": [\n        {"type": "e1"}\n\t]\n}\n'
)
NEWER = b'<svg id="newer"/>'  # OS 1.2.6's own version of a file OS 1.2.1 has too
STOCK_LISTS = 'filter_types=1,fx_types=1,lfo_types=1,seq_types=1,engine_types=1'
# As Open-XY's source build leaves it: two filters on the line of the list's `]`, an effect and a player appended
# after the last official entry. Its builder never touched filter_types.
SOURCE_BUILT = (
    STOCK.replace(
        b'        }\n    ],\n\t"fx',
        b'        }\n    , {"type": "trine", "id": 11}, {"type": "septet", "id": 7}],\n\t"fx',
    )
    .replace(
        b'"id": 1\n        }',
        b'"id": 1\n        },\n        {\n            "type": "kiln",\n            "id": 37\n        }',
    )
    .replace(b'"id": 5}', b'"id": 5},\n        {\n            "type": "hocket",\n            "id": 15\n        }')
)
SOURCE_EXTRAS = {  # its seven files: an aux preset and its machines' screens
    'aux_presets/cv/init.json': b'{}',
    **{
        'display/%s.svg' % name: b'<svg id="%s"/>' % name.encode()
        for name in ('hocket', 'kiln', 'm3_main', 'm3_setup', 'morphcapture', 'septet')
    },
}


def copy_tree(source, target):
    """source copied to target, its hard links (content files and their blobs) kept as links."""
    copies = {}

    def copy(path, to):
        stat = os.stat(path)
        if stat.st_ino in copies:
            os.link(copies[stat.st_ino], to)
        else:
            shutil.copy2(path, to)
            copies[stat.st_ino] = to

    shutil.copytree(source, target, copy_function=copy)


class UninstallBase(AdoptBase):
    """A simulator after the first start (official content, OS 1.2.1 in the library), the uninstall's helpers."""

    otp = None
    sizes_off = 0  # not 0: the factory files' sizes never add up, so a look (mode 2, the page) runs the whole check
    seed = staticmethod(seeder({}, STOCK))

    def setUp(self):
        super().setUp()
        official = official_env({**OFFICIAL, 'op1_factory.json': STOCK}, STOCK, STOCK_LISTS)
        size = sum(map(len, {**OFFICIAL, 'op1_factory.json': STOCK}.values())) + self.sizes_off
        self.enterContext(patch.dict(os.environ, {ENV: official, 'XYF_SIM_OFFICIAL_BYTES': str(size)}))
        kept = self.work / 'set-up'  # the class's OP-XY once its first start has run, as copy_seed copies it
        if kept.exists():  # the first start (0.7 s) is run once a class, then copied
            copy_tree(kept / 'yaffs2', self.root)
            for name in ('bootpart.bin', 'log.txt'):  # (tests count the log's lines from the first start on)
                if (kept / name).exists():
                    shutil.copy(kept / name, self.dir / name)
            self.power_on(self.otp)
            self.sim.settle()  # its start-up work done, as a host finds it
            self.quiet()
            return
        self.start(seed=self.seed, otp=self.otp)
        self.wait(lambda: self.lines('setup: ended'), 'first start')
        record = self.root / 'xy-forever/onboarding.json'
        self.wait(
            lambda: (
                record.exists()
                and record.read_bytes() == native_json.record(native_json.ONBOARDING_SCHEMA, {'state': 'done'})
            ),
            'the setup done',
        )
        for pressed in (1, 0):  # the tutorial it offers: skipped
            self.assertTrue(self.sim.control(f'realkey {STOP} {pressed}').get('ok'))
        self.sim.settle()
        self.quiet()
        copy_tree(self.root, kept / 'yaffs2')
        for name in ('bootpart.bin', 'log.txt'):
            if (self.dir / name).exists():
                shutil.copy(self.dir / name, kept / name)

    def preview(self, mode=1):
        """What the uninstall offers: after the whole check (mode 1), or by names and sizes (2, as today's hosts)."""
        result = []
        code, payload = self.dev.call(ids.RESTORE_STATUS, struct.pack('<I', mode))
        self.assertEqual(code, ids.S_OK)
        self.assertNotEqual(struct.unpack_from('<I', payload)[0], 0)

        def checked():
            code, payload = self.dev.call(ids.RESTORE_STATUS, bytes(4))
            if code == ids.S_BUSY:
                return False
            self.assertEqual(code, ids.S_OK)
            job, done, os, content, target, token, name = struct.unpack('<6I96s', payload)
            if job:
                return False
            self.assertEqual(done, 1)
            result.extend((os, content, target, token, name.rstrip(b'\0').decode()))
            return True

        self.wait(checked, 'restore preview')
        return result

    def start_job(self, token=None):
        data = struct.pack('<I', 1) if token is None else struct.pack('<II', 1, token)
        code, payload = self.dev.call(ids.UNINSTALL_START, data)
        self.assertEqual(code, 0)
        self.assertEqual(len(payload), 20)
        return struct.unpack_from('<I', payload)[0]

    def failed_check(self):
        """A client's restore check that ends without an answer: its job's detail."""
        code, payload = self.dev.call(ids.RESTORE_STATUS, struct.pack('<I', 1))
        self.assertEqual(code, ids.S_OK)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'the check failed')
        job = self.job()[1]
        self.assertEqual(job['job'], struct.unpack_from('<I', payload)[0])
        code, payload = self.dev.call(ids.RESTORE_STATUS, bytes(4))
        _, checked, _, _, target, token = struct.unpack_from('<6I', payload)
        self.assertEqual((code, checked, target, token), (ids.S_OK, 0, 0, 0))
        return job['detail']

    def uninstalled(self, content=True):
        """The uninstall to its end: OS 1.2.1 in the boot partition, nothing of XY Forever's; with the complete factory
        set (content) the dev-menu marker gone too."""
        self.wait(lambda: self.lines('menu: usb line: Restarting into OP-XY 1.2.1'), "the uninstall's end")
        written = self.sim.control('partition')  # as the stock reader opens it
        self.assertEqual(
            (written.get('size'), written.get('sha256')), (len(self.image), hashlib.sha256(self.image).hexdigest())
        )
        for name in ('xy-forever', 'open-xy', 'os.ldr', 'previous-os.ldr'):
            self.assertFalse((self.root / name).exists(), name)
        if content:
            self.assertFalse((self.root / 'bootloader.dev').exists())

    def press(self, key):
        for pressed in (1, 0):
            self.assertTrue(self.sim.control(f'realkey {key} {pressed}').get('ok'))

    def files(self):
        """Every file outside XY Forever's folder: its bytes and which one it is."""
        return {
            p.relative_to(self.root).as_posix(): (p.stat().st_ino, p.read_bytes())
            for p in self.root.rglob('*')
            if p.is_file() and 'xy-forever' not in p.relative_to(self.root).parts
        }

    def until_more(self, marker, act):
        """act (the OP-XY's own keys or knobs), then until the log has one more `marker` line."""
        seen = len(self.lines(marker))
        act()
        self.wait(lambda: len(self.lines(marker)) > seen, marker)

    def uninstall_page(self):
        """home's last row and one back (knob 1), Device (its push), uninstall (knob 1, its push): the Uninstall page, with the OP-XY's own knobs and keys (2 a detent, clamped at the last row)."""
        for marker, act in (
            ('menu: screen 0 row 3 ', lambda: self.sim.control('knob 1 3 10')),
            ('menu: screen 0 row 4 ', lambda: self.sim.control('knob 1 -2')),
            ('menu: screen 14 ', lambda: self.press(KNOB1)),
            ('menu: screen 14 row 4 setting 8', lambda: self.sim.control('knob 1 3 4')),
            (f'menu: screen {UNINSTALL_PAGE} ', lambda: self.press(KNOB1)),
        ):
            self.until_more(marker, act)

    def hold_m2(self, full=True):
        """m2 held on the Uninstall page: to the band's end (full), or let go as soon as it shows."""
        self.wait(lambda: self.lines('menu: uninstall restores: 2'), 'verified stock')
        done = len(self.lines('menu: hold done at '))
        self.assertTrue(self.sim.control(f'realkey {M2} 1').get('ok'))
        if full:  # the uninstall's own screen has the keys from there
            self.wait(lambda: len(self.lines('menu: hold done at ')) > done, 'the band filled')
            self.assertTrue(self.sim.control(f'realkey {M2} 0').get('ok'))
            return
        self.wait(lambda: self.lines('menu: hold begins at '), 'the band started')
        self.until_more(f'menu: screen {UNINSTALL_PAGE} ', lambda: self.sim.control(f'realkey {M2} 0'))


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class ManagedUninstall(UninstallBase):
    otp = OTP

    def switch_away(self, catalog, incomplete=True):
        # Changes since setup become part of the migrated 1.2.1 set.
        live = self.root / 'content'
        # As an owner replacing a sealed factory file, detach the live name first.
        (live / 'op1_factory.json').unlink()
        (live / 'display/synth.svg').unlink()
        if incomplete:
            blob = self.root / 'xy-forever/blobs' / hashlib.sha256(OFFICIAL['display/synth.svg']).hexdigest()
            blob.unlink()
        (live / 'op1_factory.json').write_bytes(catalog)
        (live / 'display/synth.svg').write_bytes(b'owner edit')
        inbox = self.root / 'xy-forever/inbox'
        inbox.mkdir(exist_ok=True)
        (inbox / 'new.tfw').write_bytes(firmware(extra=[(packs.PREFIX + 'display/synth.svg', NEWER)]))
        self.sim.control('power play')
        self.connect()
        self.sim.settle()
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.assertEqual(device_jobs.converge(self.dev, device_jobs.SAVED)[0], ids.S_OK)
        self.wait(self.in_os, 'booted managed firmware')
        self.assertTrue((self.root / 'xy-forever/content-official/managed.sha256').is_file())
        self.assertEqual((live / 'op1_factory.json').read_bytes(), FACTORY['op1_factory.json'])
        (live / 'stray.svg').write_bytes(b'unlisted')
        self.sim.control('power play')
        self.connect()
        self.sim.settle()
        self.quiet()

    @pytest.mark.gate
    def test_complete_recovery_replaces_a_modified_set_without_a_library_entry(self):
        self.switch_away(b'{"unrecognized":true}', incomplete=False)
        manager = self.root / 'xy-forever'
        edited = self.root / 'content/display/synth.svg'  # an owner's file again, which a switch would keep
        edited.unlink()
        edited.write_bytes(b'later owner edit')
        shutil.rmtree(manager / 'firmware/opxy-121')
        (self.root / sim.STOCK_UPGRADE).unlink()
        (self.root / 'firmware.version').write_bytes(b'1.2.6+0\n')
        os, content, target, token, name = self.preview()
        self.assertEqual((os, content, target, name), (1, 1, 1, 'OP-XY 1.2.1'))
        self.assertTrue(token)
        self.start_job(token)
        steps = []

        def restored():
            status = self.job()[1]
            steps.append(status['steps'])
            return status['phase'] == 7

        self.wait(restored, 'the content restored')
        self.assertEqual(steps, sorted(steps))  # a waiting host sees it work
        self.assertGreater(steps[-1], len(self.image) // 16384)
        self.wait(lambda: not manager.exists(), 'verified recovery')
        self.bar_moves_on(sum(map(len, {**OFFICIAL, 'op1_factory.json': STOCK}.values())))
        self.uninstalled()
        self.assertEqual((self.root / 'firmware.version').read_bytes(), b'1.2.1+0\n')
        self.assertFalse((self.root / 'content/stray.svg').exists())
        for path, data in {**OFFICIAL, **KEPT, 'op1_factory.json': STOCK}.items():
            live = self.root / 'content' / path
            self.assertEqual(live.read_bytes(), data, path)
            if path not in KEPT:
                self.assertEqual(live.stat().st_nlink, 1)
                self.assertTrue(live.stat().st_mode & 0o200)

    def bar_moves_on(self, content):
        """The uninstall's dots never went back, each step has its own, and restoring the content (bytes) is most."""
        frames = list(self.bar_frames())
        first = max(i for i, f in enumerate(frames) if f[4] == 'Checking device files')
        frames = frames[first:]
        dots = [f[1] for f in frames]
        self.assertEqual(dots, sorted(dots))
        self.assertLess(dots[0], 2)
        self.assertEqual({f[0] for f in frames}, {1, 2, 3, 4, 5})
        restored = [f for f in frames if f[4] == 'Restoring OP-XY 1.2.1 content']
        self.assertEqual({f[3] for f in restored} - {0}, {content})
        self.assertGreater(restored[-1][1] - restored[0][1], 150)
        # the boot partition's write, inside one call: counted as written, then as read back
        for title in ('Installing OP-XY 1.2.1', 'Verifying OP-XY 1.2.1'):
            counts = [f[2] for f in frames if f[0] == 4 and f[4] == title]
            self.assertGreater(len(set(counts)), 2, title)
            self.assertEqual(counts, sorted(counts))
        self.assertLess(next(f[1] for f in frames if f[0] == 5), 340)  # removing the files: the rest of the bar

    def boots_newer(self, extras):
        """A plain power-on after an unfinished restore: the startup firmware with exactly its own files."""
        self.dev.t.close()
        self.dev = None
        self.sim.control('power plain')
        self.wait(self.in_os, 'the startup firmware')
        content = self.root / 'content'
        files = {p.relative_to(content).as_posix(): p.read_bytes() for p in content.rglob('*') if p.is_file()}
        self.assertEqual(files, {**FACTORY, **KEPT, 'display/synth.svg': NEWER, **extras})
        self.assertFalse((self.root / 'xy-forever/recovery/restored').exists())

    @pytest.mark.gate  # one device: a cut in the restore, then a failure after it
    def test_an_unfinished_restore_gives_the_startup_firmware_its_files_back(self):
        """The restored files are ordinary ones, as an owner's are: a switch must not keep them for that."""
        self.switch_away(STOCK, incomplete=False)
        self.sim.set('rename_fault_kind', 2)
        token = self.preview()[3]
        self.sim.set('rename_fault', 5)  # log, marker, then two of the four stock files
        self.start_job(token)
        self.wait(lambda: self.sim.status()['cuts'] == 1, 'the cut')
        self.assertEqual((self.root / 'content/display/synth.svg').read_bytes(), OFFICIAL['display/synth.svg'])
        self.boots_newer({'stray.svg': b'unlisted'})
        self.sim.control('power play')
        self.connect()
        self.sim.settle()
        self.quiet()
        self.start_job(self.preview()[3])
        self.wait(lambda: self.lines('menu: usb line: Verifying OP-XY 1.2.1'), 'every file restored')
        self.sim.set('fail_unmount', 1)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'failed filesystem close')
        self.sim.set('fail_unmount', 0)
        self.boots_newer({})  # the finished restore had removed the unlisted file

    @pytest.mark.gate
    def test_stock_os_without_a_managed_factory_source_is_unavailable(self):
        self.switch_away(SOURCE_BUILT)
        shutil.rmtree(self.root / 'xy-forever/firmware/opxy-121')
        self.assertEqual(self.preview(), [1, 0, 0, 0, ''])
        self.start_job()
        self.wait(lambda: self.job()[1]['phase'] == 9, 'missing managed source')
        self.assertIn('Add 1.2.1 .tfw', self.job()[1]['detail'])
        said = "uninstall failed | OP-XY 1.2.1's factory files are missing. | Add OP-XY 1.2.1's .tfw on the website."
        self.wait(lambda: self.lines('menu: uninstall end: ') == [said], 'its end on the screen')
        self.assertEqual((self.root / 'content/op1_factory.json').read_bytes(), FACTORY['op1_factory.json'])
        self.assertTrue((self.root / 'xy-forever/recovery/os.ldr').exists())

    @pytest.mark.gate
    def test_uninstall_checks_the_migrated_set_after_switching_back(self):
        self.switch_away(SOURCE_BUILT)
        self.start_job()
        manager = self.root / 'xy-forever'
        self.sim.set('a_slow_ms', 5)

        def removed():  # its folders are emptied while a host reads the screen: the reply is written over their names
            if manager.exists() and not (manager / 'blobs').exists():
                self.dev.call(ids.SCREEN, bytes(4))
            return not manager.exists()

        self.wait(removed, 'managed stock restore')
        self.uninstalled(content=False)
        self.assertFalse((self.root / 'content/stray.svg').exists())
        expected = {**OFFICIAL, **KEPT, 'op1_factory.json': STOCK, 'display/synth.svg': b'owner edit'}
        for path, data in expected.items():
            self.assertEqual((self.root / 'content' / path).read_bytes(), data, path)

    @pytest.mark.gate
    def test_unrecognized_migrated_catalog_stops_before_boot_write(self):
        self.switch_away(b'{"unrecognized":true}')
        self.start_job()
        self.wait(lambda: self.job()[1]['phase'] == 9, 'catalog refused')
        self.assertIn('content: check fail', self.job()[1]['detail'])
        self.assertTrue((self.root / 'content/stray.svg').exists())
        self.assertTrue((self.root / 'xy-forever/firmware/opxy-121/os.ldr').exists())
        raw = self.dir / 'bootpart.bin'
        self.assertFalse(raw.exists() and any(raw.read_bytes()[:512]))


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class LargeFiles(UninstallBase):
    """Factory files of the sizes around A's pieces and B's reads, one of them over two reads long."""

    sizes_off = 1
    files = recovery.LargeReads.files
    long = recovery.LargeReads.LONG

    def setUp(self):
        self.enterContext(patch.dict(OFFICIAL, self.files))
        super().setUp()

    @pytest.mark.gate
    def test_a_check_left_within_a_read_ends_and_the_uninstall_restores_every_size(self):
        faults = len(self.lines('fault: read failed'))
        self.sim.set('a_slow_ms', 20)
        self.uninstall_page()
        self.sim.set('read_fault_kind', 3)
        self.sim.set('read_fault', 11)  # the third piece of the long file's second read: one mark that it is out
        self.wait(lambda: len(self.lines('fault: read failed')) > faults, 'within the second read')
        job = self.job()[1]['job']
        self.until_more('menu: screen 14 ', lambda: self.press(M1))
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'the check stopped')
        self.assertEqual((self.job()[1]['job'], self.job()[1]['detail']), (job, 'Check stopped'))
        self.start_job(self.preview()[3])  # the next check reads that file again, and the restore copies all
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the uninstall')
        for path, data in {**OFFICIAL, **KEPT, 'op1_factory.json': STOCK}.items():
            live = self.root / 'content' / path
            self.assertEqual(live.read_bytes(), data, path)
            self.assertEqual(live.stat().st_nlink, 1, path)


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PreviousUninstall(UninstallBase):
    """The previous OS's content is installed, its own files only in content/ (as the first start leaves them), when
    the complete stock set is restored."""

    otp = OTP
    OWN = {'display/fm2op.svg': b'<svg/>', 'presets/fm2op/init.json': b'{}', 'aux_presets/cv/one.json': b'{}'}

    def seed(self, root):
        seeder(self.OWN, STOCK)(root)
        image = assemble(stock(), profile_for(stock()), (b'OPEN 0.0.6-1.2.1\0' + bytes(12288))[:12288])
        (root / 'previous-os.ldr').write_bytes(image)

    def own(self):
        return {path for path in self.OWN if (self.root / 'content' / path).is_file()}

    def state(self):
        return native_json.content_state_head((self.root / 'xy-forever/content-state.json').read_bytes())

    def boots_previous(self):
        """A plain power-on: whatever was cut is put back, then the previous OS starts with its own files."""
        self.dev.t.close()
        self.dev = None
        self.sim.set('a_silent', 0)  # as cut() leaves it
        self.sim.control('power plain')
        self.wait(self.in_os, 'the previous OS')
        self.assertEqual((self.state()['state'], self.state().get('entry')), ('installed', 'previous'))
        for path, data in {**OFFICIAL, **self.OWN, 'op1_factory.json': STOCK}.items():
            self.assertEqual((self.root / 'content' / path).read_bytes(), data, path)
        self.assertFalse((self.root / 'xy-forever/job.json').exists())

    def restore(self):
        os, content, target, token, _ = self.preview()
        self.assertEqual((os, content, target), (1, 1, 1))
        self.start_job(token)

    @pytest.mark.gate
    def test_a_finished_uninstall_leaves_only_stock_files(self):
        self.assertEqual(self.own(), set(self.OWN))
        edited = self.root / 'content/display/synth.svg'
        edited.unlink()
        edited.write_bytes(b'owner edit')
        self.restore()
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the uninstall')
        self.uninstalled()
        content = self.root / 'content'
        files = {p.relative_to(content).as_posix(): p.read_bytes() for p in content.rglob('*') if p.is_file()}
        self.assertEqual(files, {**OFFICIAL, **KEPT, 'op1_factory.json': STOCK})
        self.assertFalse((content / 'presets/fm2op').exists())

    @pytest.mark.gate
    def test_a_failure_before_the_boot_write_keeps_the_previous_os(self):
        self.restore()
        self.wait(lambda: self.lines('menu: usb line: Verifying OP-XY 1.2.1'), 'the private upload')
        self.sim.set('fail_unmount', 1)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'failed filesystem close')
        raw = self.dir / 'bootpart.bin'
        self.assertFalse(raw.exists() and any(raw.read_bytes()[:512]))
        self.assertEqual((self.state()['state'], self.own()), ('official', set()))
        self.sim.set('fail_unmount', 0)
        self.sim.control('power play')
        self.connect()
        self.sim.settle()
        self.quiet()
        self.assertEqual(device_jobs.converge(self.dev, device_jobs.ONCE, 'previous')[0], ids.S_OK)
        self.wait(self.in_os, 'the previous OS')
        self.assertEqual(self.own(), set(self.OWN))

    @pytest.mark.gate
    def test_a_boot_image_that_does_not_check_leaves_xy_forever_and_the_previous_os(self):
        """The restart from inside the stock writer (install_commit): as a power cut at that point."""
        # an active version, as on every OP-XY (its image not looked at here)
        old = (struct.pack('<3IB', 3, 16, zlib.crc32(bytes(16)), 1) + bytes(499)) + bytes(1024)
        (self.dir / 'bootpart.bin').write_bytes(old)
        self.sim.set('boot_fault', 2)
        boots = self.sim.status()['b_boots']
        self.restore()
        self.wait(lambda: self.sim.status()['b_boots'] > boots and self.sim.status()['listening'], 'the restart')
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(raw[: len(old)], old)
        self.assertFalse(any(raw[0x400000 : 0x400000 + 512]))  # no sector 0 written
        self.sim.set('boot_fault', 0)
        kept = self.root / 'xy-forever/log/menu.txt'  # the menu writes it once it is idle
        self.wait(lambda: kept.is_file() and 'restart: install refused' in kept.read_text(), 'the reason in the log')
        self.boots_previous()

    @pytest.mark.gate
    def test_a_boot_image_that_fails_too_late_keeps_the_menu_until_the_uninstall_works(self):
        """No whole version is left (3, then 1 on top of it): no restart. Uninstalling again repairs it."""
        boots = self.sim.status()['b_boots']
        for fault in (3, 1):
            self.sim.set('boot_fault', fault)
            self.restore()
            self.wait(lambda: self.job()[1]['phase'] == 9, 'the failed check')
            job = self.job()[1]
            self.assertEqual(
                (job['code'], job['detail'][:29]), (ids.S_UNINSTALL_AGAIN, 'Do not turn off, uninstall ag')
            )
            self.assertEqual(self.dev.once(ids.REBOOT, struct.pack('<I', 2))[0], ids.S_UNINSTALL_AGAIN)
        again = 'Uninstall failed: do not turn off, uninstall again.'
        self.wait(lambda: len(self.lines('menu: uninstall end: ')) == 2, 'its end on the screen')
        said = "uninstall failed | The OP-XY can't start as it is. | Do not turn off, uninstall again."
        self.assertEqual(self.lines('menu: uninstall end: ')[-1], said)
        self.press(M1)  # back: every page keeps the line
        self.wait(lambda: self.lines('menu: usb line: ')[-1].startswith(again), 'the line on the menu')
        self.sim.set('boot_fault', 0)
        self.assertEqual(self.sim.status()['b_boots'], boots)
        self.assertTrue((self.root / 'xy-forever/firmware').is_dir())
        self.restore()
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the uninstall')
        self.wait(lambda: self.sim.status()['b_boots'] > boots, 'its restart')

    @pytest.mark.gate
    def test_a_failed_restore_says_to_finish_or_undo_it(self):
        self.fault(7, kind=1)  # the second stock file
        self.wait(lambda: self.job()[1]['phase'] == 9, 'the failed restore')
        self.assertEqual(self.state()['state'], 'switching')
        self.assertEqual(self.failed_check(), 'Finish or undo the switch first')
        self.uninstall_page()
        self.wait(lambda: self.lines('menu: uninstall check: '), 'the page')
        said = "The last content change isn't finished. | Boot first, then uninstall."
        self.assertEqual(self.lines('menu: uninstall check: ')[-1], said)
        self.boots_previous()

    @pytest.mark.gate
    def test_a_cut_while_the_files_move_goes_back_to_the_previous_os(self):
        inbox = self.root / 'xy-forever/inbox'
        inbox.mkdir(exist_ok=True)
        (inbox / 'new.tfw').write_bytes(firmware())  # waits for the content change: imported once that is undone
        self.cut(3)
        self.assertEqual((self.state()['state'], len(self.own())), ('installed', 1))
        self.boots_previous()
        self.assertFalse((inbox / 'new.tfw').exists())
        self.assertTrue((self.root / 'xy-forever/firmware/opxy-126').is_dir())

    @pytest.mark.sweep
    def test_a_cut_anywhere_in_the_restore_goes_back_to_the_previous_os(self):
        for at, left in ((4, ('installed', 0)), (5, ('switching', 0)), (7, ('switching', 0)), (10, ('official', 0))):
            with self.subTest(cut=at):
                if at > 4:
                    self.tearDown()
                    self.setUp()
                self.cut(at)
                self.assertEqual((self.state()['state'], len(self.own())), left)
                self.boots_previous()

    def fault(self, at, kind):
        """The restore's renames: 1 the journal, 2 to 4 the previous OS's files, 5 the marker, 6 to 9 the stock files,
        10 the state."""
        token = self.preview()[3]
        self.sim.set('rename_fault_kind', kind)
        self.sim.set('rename_fault', at + 1)  # its log's first. Set before the start: a running job gets ahead
        self.start_job(token)

    def cut(self, at):
        """The power cut after the restore's at-th rename. A does nothing from there, so the disk stands as the cut
        leaves it until the test's own power-on: a cut of the simulator's powers on at once, and the menu puts the
        files back before a slow host has looked."""
        self.fault(at, kind=3)
        self.wait(lambda: self.sim.status()['a_silent'], 'the power cut')


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class SizesOff(UninstallBase):
    """The factory files' sizes don't add up: the page runs the whole check before it offers anything."""

    sizes_off = 1

    @pytest.mark.gate
    def test_leaving_the_uninstall_page_ends_its_check(self):
        checked = self.root / 'xy-forever/recovery/checked'
        for detail, enter in (
            ('Checking device', self.uninstall_page),
            ('Checking stock', lambda: self.press(KNOB1)),  # in the stock check itself
        ):
            self.sim.set('a_slow_ms', 300)
            enter()
            self.wait(lambda: self.job()[1]['detail'].startswith(detail), detail)
            if detail == 'Checking stock':  # far into the OS: the next piece's read is out when the check stops
                asked = self.sim.status()['to_a']
                self.wait(lambda asked=asked: self.sim.status()['to_a'] > asked + 10, 'the OS read')
            job = self.job()[1]['job']
            self.until_more('menu: screen 14 ', lambda: self.press(M1))
            self.sim.set('a_slow_ms', 0)
            self.wait(lambda: self.job()[1]['phase'] == 9, 'the check stopped')
            self.assertEqual((self.job()[1]['job'], self.job()[1]['detail']), (job, 'Check stopped'))
            self.assertFalse(checked.exists())  # not the upgrade's one check
        # Free again: the page checks from the start when it opens.
        self.until_more(f'menu: screen {UNINSTALL_PAGE} ', lambda: self.press(KNOB1))
        self.wait(lambda: self.lines('menu: uninstall restores: 2'), 'a new check')


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Look(UninstallBase):
    """The page (and a client's mode 2) names the OS by names and sizes; every byte is checked once, after the hold.
    The previous OS is there too, its content installed."""

    otp = OTP
    OWN = PreviousUninstall.OWN
    seed = PreviousUninstall.seed
    FILE = 'display/synth.svg'
    BLOB = 'xy-forever/blobs/' + hashlib.sha256(OFFICIAL[FILE]).hexdigest()

    def setUp(self):
        watched = ','.join('/yaffs2/' + p for p in (self.BLOB, 'xy-forever/recovery/os.ldr'))
        self.enterContext(patch.dict(os.environ, {'XYF_SIM_WATCH_READS': watched}))
        super().setUp()

    def reads(self):
        """How often the factory file's blob and OS 1.2.1's recovery copy were read, whole."""
        blob, image = self.sim.status()['watched_reads'][:2]
        return blob / len(OFFICIAL[self.FILE]), image / len(self.image)

    def damage(self, path, data):
        """path's bytes replaced in place, its mode and every other name of it kept."""
        file = self.root / path
        mode = file.stat().st_mode
        file.chmod(0o644)
        file.write_bytes(data)
        file.chmod(mode)

    def flipped(self, path):
        data = (self.root / path).read_bytes()
        self.damage(path, bytes([data[0] ^ 1]) + data[1:])

    def restores(self):
        return [line.split()[0] for line in self.lines('menu: uninstall restores: ')]

    def damaged(self):
        """A factory file with one wrong byte, and no library entry for OS 1.2.1: only the previous OS can come back."""
        shutil.rmtree(self.root / 'xy-forever/firmware/opxy-121')
        self.flipped(self.BLOB)

    @pytest.mark.gate
    def test_the_page_names_the_os_without_reading_it_and_the_uninstall_checks_it_once(self):
        before, written = self.reads(), self.sim.status()['storage_ops']
        self.uninstall_page()
        opened, asked = self.sim.status()['clock_ms'], self.sim.status()['to_a']
        self.wait(lambda: self.restores()[-1:] == ['2'], 'the OS named')
        self.assertLess(self.sim.status()['clock_ms'] - opened, 1000)
        self.assertEqual((self.reads(), self.sim.status()['storage_ops']), (before, written))
        self.assertLess(self.sim.status()['to_a'] - asked, 200)
        self.hold_m2()
        self.wait(lambda: self.lines('menu: usb line: Verifying OP-XY 1.2.1'), 'the content restored')
        blob, image = (now - then for now, then in zip(self.reads(), before, strict=True))
        self.assertEqual((blob, image), (2, 2))  # checked once, then used once: copied live, staged for the boot write
        self.uninstalled()

    @pytest.mark.gate
    def test_a_missing_file_and_a_wrong_size_show_before_the_hold(self):
        self.assertEqual(self.preview(2)[:3], [1, 1, 1])
        whole = (self.root / self.BLOB).read_bytes()
        self.damage(self.BLOB, whole + b' ')  # its live name is the same file
        self.assertEqual(self.preview(2)[:3], [1, 0, 1])
        self.damage(self.BLOB, whole)
        self.assertEqual(self.preview(2)[:3], [1, 1, 1])
        before = self.reads()
        (self.root / 'content' / self.FILE).unlink()
        (self.root / self.BLOB).unlink()
        self.assertEqual(self.preview(2)[:3], [1, 0, 1])
        self.assertEqual(self.reads(), before)
        self.uninstall_page()
        self.wait(lambda: self.restores()[-1:] == ['6'], 'OS 1.2.1 without them')
        for path in (sim.STOCK_UPGRADE, 'xy-forever/firmware/opxy-121/os.ldr', 'xy-forever/recovery/os.ldr'):
            self.damage(path, b'short')
        self.assertEqual(self.preview(2)[:3], [0, 0, 2])
        previous = 'xy-forever/firmware/previous/os.ldr'
        self.damage(previous, (self.root / previous).read_bytes()[:-1])
        self.assertEqual(self.preview(2), [0, 0, 0, 0, ''])

    @pytest.mark.gate
    def test_damage_of_the_right_size_is_found_after_the_hold_with_nothing_changed(self):
        self.damaged()
        before = self.files()
        self.uninstall_page()
        self.hold_m2()
        self.wait(lambda: self.restores()[-1:] == ['3'], 'the page again, with the previous OS')
        self.assertEqual(self.lines('menu: uninstall check: ')[-1], 'Damaged files found, nothing changed.')
        self.sim.settle()
        self.assertEqual(self.files(), before)
        self.assertEqual(self.job()[1]['detail'], 'Restore changed; check again')
        raw = self.dir / 'bootpart.bin'
        self.assertFalse(raw.exists() and any(raw.read_bytes()))
        # The page again: still the previous OS, never the damaged one. So for a client.
        self.until_more('menu: screen 14 ', lambda: self.press(M1))
        self.until_more(f'menu: screen {UNINSTALL_PAGE} ', lambda: self.press(KNOB1))
        self.wait(lambda: self.restores()[-1:] == ['3'], 'the previous OS')
        self.assertEqual(self.restores().count('2'), 1)
        self.assertEqual(self.preview(2)[:3], [1, 0, 2])

    @pytest.mark.gate
    def test_the_offer_after_damage_can_be_confirmed(self):
        self.damaged()
        self.uninstall_page()
        self.hold_m2()
        self.wait(lambda: self.restores()[-1:] == ['3'], 'the previous OS')
        self.assertTrue(self.sim.control(f'realkey {M2} 1').get('ok'))
        self.wait(lambda: self.lines('menu: usb line: Restarting into '), "the uninstall's end")
        self.assertTrue(self.sim.control(f'realkey {M2} 0').get('ok'))
        self.assertNotIn('1.2.1', self.lines('menu: usb line: Restarting into ')[-1])
        self.assertFalse((self.root / 'xy-forever').exists())

    @pytest.mark.gate
    def test_a_client_is_refused_when_the_whole_check_finds_damage(self):
        found = self.preview(2)
        self.assertEqual(found[:3], [1, 1, 1])
        self.flipped(self.BLOB)
        before = self.files()
        self.start_job(found[3])
        self.wait(lambda: self.job()[1]['phase'] == 9, 'the whole check')
        self.assertEqual(self.job()[1]['code'], ids.S_REFUSED)
        self.assertEqual(self.files(), before)


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Measured(UninstallBase):
    """The measuring build (xyf_build.py FRAMES_MODE), whose bar is timed on a real OP-XY."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.binary = sim.build(mode='xyf-frames')

    @pytest.mark.gate
    def test_the_holds_end_does_nothing_and_keys_show_the_moving_screens(self):
        before = self.files()
        self.uninstall_page()
        self.hold_m2()
        self.sim.advance(3000)
        self.assertEqual(self.lines('menu: uninstall: '), [])
        self.assertEqual(self.files(), before)
        for key, screen in (1, 'waiting'), (2, 'checking'), (0, 'menu'):
            self.until_more(f'frame: {screen} at ', lambda key=key: self.dev.call(ids.KEY, struct.pack('<II', key, 1)))
        self.dev.call(ids.KEY, struct.pack('<II', 3, 1))
        self.sim.advance(6000)
        self.assertTrue(self.lines('saver: on at '))


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class DeviceUninstall(UninstallBase):
    @pytest.mark.gate
    def test_settings_blocks_an_unavailable_target(self):
        self.uninstall_page()
        self.hold_m2(full=False)
        self.until_more('menu: screen 14 ', lambda: self.press(M1))
        self.assertFalse(self.lines('menu: uninstall: '))  # let go early: no uninstall
        for path in (sim.STOCK_UPGRADE, 'xy-forever/firmware/opxy-121/os.ldr', 'xy-forever/recovery/os.ldr'):
            (self.root / path).write_bytes(b'wrong')
        self.assertEqual(self.dev.call(ids.UNINSTALL_START, bytes(4))[0], ids.S_BAD_REQUEST)
        self.assertEqual(self.preview(), [0, 1, 0, 0, ''])
        self.assertEqual(self.dev.call(ids.UNINSTALL_START, struct.pack('<II', 1, 0))[0], ids.S_REFUSED)
        self.until_more(f'menu: screen {UNINSTALL_PAGE} ', lambda: self.press(KNOB1))
        self.wait(lambda: self.lines('menu: uninstall restores: 4'), 'unavailable')
        self.press(M2)
        self.assertEqual(len(self.lines('menu: hold begins at ')), 1)
        self.assertTrue((self.root / 'xy-forever').exists())

    @pytest.mark.gate
    def test_stale_preview_and_a_lost_factory_file_require_reconfirmation(self):
        stale = self.preview()[3]
        token = self.preview()[3]
        self.assertEqual(self.dev.call(ids.UNINSTALL_START, struct.pack('<II', 1, stale))[0], ids.S_REFUSED)
        path = 'display/synth.svg'
        (self.root / 'content' / path).unlink()
        (self.root / 'xy-forever/blobs' / hashlib.sha256(OFFICIAL[path]).hexdigest()).unlink()
        self.start_job(token)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'changed set')
        self.assertIn('Restore changed', self.job()[1]['detail'])
        self.assertEqual(self.preview()[:3], [1, 0, 1])
        self.assertFalse((self.root / 'xy-forever/recovery/checked').exists())  # not the upgrade's one check

    @pytest.mark.gate
    def test_space_refusal_keeps_verified_recovery_and_live_files(self):
        token = self.preview()[3]
        live = self.root / 'content/display/synth.svg'
        before = live.stat().st_ino
        self.sim.set('space', 1 << 20)
        job = self.start_job(token)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'space refusal')
        self.assertEqual(self.dev.call(ids.JOB_CANCEL, struct.pack('<I', job))[0], ids.S_STATE)  # its id is known
        self.assertRegex(self.job()[1]['detail'], r'^Free \d+\.\d MiB for stock files$')
        self.assertEqual(live.stat().st_ino, before)
        self.assertEqual((self.root / 'xy-forever/recovery/os.ldr').read_bytes(), self.image)

    @pytest.mark.gate
    def test_web_start_takes_over_the_uninstall_pages_check(self):
        """The web's start while the device's Uninstall page runs its own check: that check goes on as the
        uninstall. (Since the busy rule, the start answered busy and the web's Uninstall failed.)"""
        self.sim.set('a_slow_ms', 300)  # the page's check long enough to send the start in it
        self.uninstall_page()
        code, payload = self.dev.call(ids.UNINSTALL_START, struct.pack('<I', 1))
        self.sim.set('a_slow_ms', 0)
        self.assertEqual(code, 0)
        self.assertEqual(self.job()[1]['job'], struct.unpack_from('<I', payload)[0])
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the uninstall')

    @pytest.mark.gate
    def test_a_check_names_the_space_to_free_before_confirmation(self):
        state = self.root / 'xy-forever/content-state.json'
        before = state.read_bytes() if state.exists() else None
        self.sim.set('space', 1 << 20)
        self.assertRegex(self.failed_check(), r'^Free \d+\.\d MiB for stock files$')
        self.wait(lambda: not self.sim.status()['rw_open'], 'the storage closed')
        self.uninstall_page()
        self.wait(lambda: self.lines('menu: uninstall restores: 7'), 'the page refuses')
        said = r'^Not enough space: free \d+\.\d MiB\. \| Open this page again to check again\.$'
        self.assertRegex(self.lines('menu: uninstall check: ')[-1], said)
        self.press(M2)
        self.assertFalse(self.lines('menu: hold begins at '))
        self.assertEqual(state.read_bytes() if state.exists() else None, before)

    @pytest.mark.gate
    def test_leaving_the_page_never_ends_a_clients_check_or_uninstall(self):
        for start in (self.client_check, self.client_uninstall):
            with self.subTest(start.__name__):
                start()

    def client_check(self):
        self.sim.set('a_slow_ms', 300)
        self.assertEqual(self.dev.call(ids.RESTORE_STATUS, struct.pack('<I', 1))[0], ids.S_OK)
        self.uninstall_page()
        self.until_more('menu: screen 14 ', lambda: self.press(M1))
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: self.dev.call(ids.RESTORE_STATUS, bytes(4))[0] == ids.S_OK, 'the check')
        _, payload = self.dev.call(ids.RESTORE_STATUS, bytes(4))
        self.assertEqual(struct.unpack_from('<5I', payload), (0, 1, 1, 1, 1))

    def client_uninstall(self):
        self.sim.set('a_slow_ms', 300)
        self.until_more(f'menu: screen {UNINSTALL_PAGE} ', lambda: self.press(KNOB1))
        self.wait(lambda: self.dev.call(ids.RESTORE_STATUS, bytes(4))[0] == ids.S_BUSY, "the page's check")
        self.start_job()
        self.press(M1)
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'the uninstall')

    def boot_in_a_save(self):
        """Settings' first page: its value changed (knob 2's push), m1 home, m4 while the change is written."""
        self.until_more('menu: screen 3 ', lambda: self.press(KNOB1))
        self.sim.set('a_slow_ms', 300)  # the save long enough to press m4, then knob 1, in it
        self.press(KNOB2)
        self.press(M1)
        self.wait(lambda: self.sim.status()['rw_open'], 'the save')
        self.until_more('menu: boot waits for a save', lambda: self.press(M4))

    @pytest.mark.gate
    def test_a_boot_waiting_for_a_save_goes_only_from_home(self):
        """m4 on home during a save boots once it is written, but not once home is left: it booted
        from any page, the Uninstall page too."""
        self.sim.set('hold_clock', 1)  # only the test's advances: a slow host would find the save over
        self.until_more('menu: screen 0 row 3 ', lambda: self.sim.control('knob 1 3 10'))  # Settings
        self.boot_in_a_save()
        self.until_more('menu: screen 3 ', lambda: self.press(KNOB1))
        self.sim.set('a_slow_ms', 0)
        self.sim.advance(2000)
        self.assertEqual(self.lines('menu: boots '), [])
        self.until_more('menu: screen 0 ', lambda: self.press(M1))
        self.boot_in_a_save()
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: self.lines('menu: boots the default '), 'the boot after the save')

    @pytest.mark.gate
    def test_a_question_over_the_page_ends_the_hold(self):
        """A computer's first request asks its question while m2 is held: the release goes to the question, and the bar
        went on to its end and uninstalled."""
        self.sim.stop()
        settings = {'confirm': True, 'power_on': 'play', 'usb': 'mtp_serial', 'saver': '1', 'workspaces': False}
        (self.root / 'xy-forever/settings.json').write_bytes(native_json.record('xy-forever.settings', settings))
        self.power_on(self.otp, ask=True)
        self.uninstall_page()
        self.wait(lambda: self.lines('menu: uninstall restores: 2'), 'verified stock')
        self.assertTrue(self.sim.control(f'realkey {M2} 1').get('ok'))
        self.wait(lambda: self.lines('menu: hold begins at '), 'the bar started')
        code, _ = self.dev.once(ids.JOB_STATUS, struct.pack('<I', 0))
        self.assertEqual((code, self.lines('trust: asks')), (ids.S_WAITING, ['']))
        self.assertTrue(self.sim.control(f'realkey {M2} 0').get('ok'))
        self.sim.advance(3000)
        self.assertEqual(self.lines('menu: uninstall: '), [])

    @pytest.mark.gate
    def test_first_connection_during_settings_uninstall_keeps_the_stock_stage(self):
        extra = self.root / 'xy-forever/stage2'
        extra.mkdir(exist_ok=True)
        (extra / 'main.xys2').write_bytes(stage2_file())
        (self.root / 'os.ldr').write_bytes(b'installer')
        self.dev.t.close()
        self.dev = None
        self.sim.control('power play')
        self.sim.wait_listening(10)
        self.quiet()
        self.uninstall_page()
        self.hold_m2()
        self.wait(lambda: self.lines('menu: usb line: Checking OP-XY 1.2.1'), 'local stock read')
        previous = self.sim.status()['stage2_opens']
        self.connect()  # first HELLO this boot, while Settings owns staging
        self.assertEqual(self.sim.status()['stage2_opens'], previous)
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'stock writer and cleanup')
        self.uninstalled()

    @pytest.mark.gate
    def test_web_start_goes_on_after_disconnect_from_the_library_copy(self):
        """The web's start: the host disconnects once the job is accepted; the root image is restored and the boot
        cleanup finishes without it, after Open-XY built from source left its files and catalog entries. With
        upgrade/firmware/blackfin/bin/os.ldr missing, the library's OS 1.2.1 (hash-checked as stock 1.2.1 again) is
        written."""
        (self.root / sim.STOCK_UPGRADE).unlink()
        (self.root / 'xy-forever/recovery/os.ldr').unlink()
        (self.root / 'os.ldr').write_bytes(b'earlier installer')
        for path, data in SOURCE_EXTRAS.items():
            (self.root / 'content' / path).parent.mkdir(parents=True, exist_ok=True)
            (self.root / 'content' / path).write_bytes(data)
        (self.root / 'content/op1_factory.json').unlink()  # replace the sealed live alias
        (self.root / 'content/op1_factory.json').write_bytes(SOURCE_BUILT)
        (self.root / 'bootloader.dev').touch()
        folder = self.root / 'xy-forever/saved'
        folder.mkdir()
        (folder / 'linked').symlink_to(self.root / 'content/user', target_is_directory=True)
        job = self.start_job()
        code, status = self.job()
        self.assertEqual((code, status['job']), (0, job))
        self.dev.t.close()
        self.dev = None
        self.wait(lambda: not (self.root / 'xy-forever').exists(), 'autonomous stock restore')
        self.uninstalled()
        self.assertFalse(any((self.root / 'content' / path).exists() for path in SOURCE_EXTRAS))
        self.assertEqual((self.root / 'content/op1_factory.json').read_bytes(), STOCK)
        for path, expected in KEPT.items():
            self.assertEqual((self.root / 'content' / path).read_bytes(), expected)
        raw = (self.dir / 'bootpart.bin').read_bytes()
        self.assertEqual(struct.unpack_from('<3I', raw), (3, len(self.image), zlib.crc32(self.image)))

    @pytest.mark.gate
    def test_power_loss_after_first_standalone_file_keeps_recovery_for_retry(self):
        token = self.preview()[3]
        manager = self.root / 'xy-forever'
        live = self.root / 'content/display/synth.svg'
        blob = manager / 'blobs' / hashlib.sha256(OFFICIAL['display/synth.svg']).hexdigest()
        self.assertTrue(live.samefile(blob))
        # Save log, switching marker, first verified file.
        self.sim.set('rename_fault_kind', 2)
        self.sim.set('rename_fault', 3)
        self.start_job(token)
        self.wait(lambda: self.sim.status()['cuts'] == 1, 'cut after first restored file')
        self.assertFalse(live.samefile(blob))
        self.assertEqual(live.read_bytes(), blob.read_bytes())
        self.assertEqual((manager / 'recovery/os.ldr').read_bytes(), self.image)
        state = native_json.content_state_head((manager / 'content-state.json').read_bytes())
        self.assertEqual(state['state'], 'switching')
        self.sim.control('power play')
        self.connect()
        self.sim.settle()
        self.quiet()
        self.start_job(self.preview()[3])
        self.wait(lambda: not manager.exists(), 'retry after cut')
        self.uninstalled()
        for path, data in {**OFFICIAL, **KEPT, 'op1_factory.json': STOCK}.items():
            self.assertEqual((self.root / 'content' / path).read_bytes(), data)

    @pytest.mark.gate
    def test_failed_checkpoint_stops_before_writing_boot(self):
        (self.root / 'os.ldr').write_bytes(b'installer')
        self.start_job()
        # past the private upload's writes (its own unmount and remount: the line comes before them), then the close
        self.wait(lambda: self.lines('menu: usb line: Verifying OP-XY 1.2.1'), 'the private upload')
        self.sim.set('fail_unmount', 1)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'failed filesystem close')
        self.assertEqual(self.job()[1]['detail'], 'Storage close failed')
        self.wait(lambda: self.lines('menu: uninstall end: '), 'its end on the screen')
        said = "uninstall failed | Can't install OP-XY 1.2.1. | XY Forever is still installed: uninstall again."
        self.assertEqual(self.lines('menu: uninstall end: ')[-1], said)
        self.assertTrue((self.root / 'xy-forever/firmware/opxy-121/os.ldr').exists())
        raw = self.dir / 'bootpart.bin'
        self.assertFalse(raw.exists() and any(raw.read_bytes()[:512]))

    @pytest.mark.gate
    def test_a_failure_after_the_os_was_written_says_that_it_is_installed(self):
        """Kept: that end read "uninstall failed", with the OS in place."""
        self.start_job()
        self.sim.set('hold_clock', 1)  # only the test's advances: a slow host would find the disk closed already
        self.wait(lambda: self.lines('menu: usb line: Removing XY Forever files'), 'the OS written')
        self.sim.set('fail_unmount', 1)
        self.sim.set('hold_clock', 0)
        self.wait(lambda: self.job()[1]['phase'] == 9, 'failed filesystem close')
        self.assertEqual(self.job()[1]['detail'], 'OP-XY 1.2.1 written; close fail'[:31])
        self.wait(lambda: self.lines('menu: uninstall end: '), 'its end on the screen')
        said = 'OP-XY 1.2.1 installed | Some XY Forever files may be left. | Turn the OP-XY off and on to start it.'
        self.assertEqual(self.lines('menu: uninstall end: ')[-1], said)

    @pytest.mark.gate
    def test_content_root_must_be_a_real_folder(self):
        source = self.root / 'elsewhere'
        (self.root / 'content').rename(source)
        (self.root / 'content').symlink_to(source, target_is_directory=True)
        (source / 'keep').write_text('owner file')
        self.start_job()
        self.wait(lambda: self.job()[1]['phase'] == 9, 'root link refusal')
        self.assertEqual(self.job()[1]['detail'], 'Invalid content folder')
        self.wait(lambda: self.lines('menu: uninstall end: '), 'its end on the screen')
        said = (
            'uninstall failed | Some system files are missing or wrong. | Reinstall OP-XY 1.2.1: hold COM at power-on.'
        )
        self.assertEqual(self.lines('menu: uninstall end: ')[-1], said)
        self.assertEqual((source / 'keep').read_text(), 'owner file')

    @pytest.mark.sweep
    def test_cuts_across_root_publication_boot_commit_and_cleanup(self):
        """The device writer touches only the inactive slot until its commit. Check both complete images at each cut
        point: one run, held after each storage operation in question (the disk as a cut there leaves it), then cut."""
        manager = (verified_build(self) / 'candidate.ldr').read_bytes()
        (self.root / 'os.ldr').write_bytes(manager)
        seed = self.dir / 'installed'
        shutil.copytree(self.root, seed)
        media = self.dir / 'bootpart.bin'
        # The existing, active XY Forever boot image in slot 1 (the simulator accepts plaintext fixtures).
        header = bytearray(512)
        struct.pack_into('<3I', header, 0, 3, len(manager), zlib.crc32(manager))
        header[12] = 1
        first_image = header + manager
        # Persistent changes in this clean-content run: create/write/close temporary OS, rename, stock
        # writer erase blocks / 128-sector body writes / commit / retire, then manager tree deletions.
        pieces = (len(self.image) + 4095) // 4096

        def fresh_sim():
            self.dev.t.close()
            self.sim.stop()
            shutil.rmtree(self.root)
            sim.copy_seed(seed, self.root)
            media.write_bytes(first_image)
            self.sim = sim.Simulator(self.root, media, binary=self.binary, log=self.dir / 'cut.log').start()
            self.connect()
            self.quiet()

        fresh_sim()
        # Measure the operations through publication on the same fixture. A cut
        # here also establishes the last durable point before any boot writes.
        self.sim.set('rename_fault_kind', 2)
        self.sim.set('rename_fault', 9)  # log, marker, 4 files, state, log, root
        before = self.sim.status()['storage_ops']
        self.start_job()
        self.wait(lambda: self.sim.status()['cuts'] == 1, 'root publication')
        cut_log = (self.dir / 'cut.log').read_text()
        publish = int(cut_log.split('power cut after storage operation ')[-1].split()[0]) - before
        self.assertEqual((self.root / 'os.ldr').read_bytes(), self.image)
        erases = (len(self.image) + 512 + 65535) // 65536
        bodies = (len(self.image) // 512 + 1 + 127) // 128
        commit = publish + erases + bodies + 1
        points = (1, pieces // 2, publish - 1, publish, commit - 1, commit, commit + 1, commit + 3)
        fresh_sim()
        for done, at in zip((0, *points), points, strict=False):
            with self.subTest(cut=at):
                if at == points[-1]:
                    self.sim.set('cut_after', at - done)
                    self.sim.set('hold_after', 0)
                    self.wait(lambda: self.sim.status()['cuts'] == 1, 'simulated power loss')
                else:
                    self.sim.set('hold_after', at - done)
                    if not done:
                        self.start_job()
                    self.wait(lambda: self.sim.status()['hold_after'] == -1, 'the storage operation')
                raw = media.read_bytes()
                # Which complete images can the real bootloader choose? It tests slot 1 first.
                old = raw[12]
                second = raw[0x400000:]
                new = len(second) >= 512 and second[12]
                self.assertEqual(bool(old), at <= commit)
                self.assertEqual(bool(new), at >= commit)
                if old:
                    self.assertEqual(raw[512 : 512 + len(manager)], manager)
                    self.assertTrue((self.root / 'xy-forever/firmware/opxy-121/os.ldr').is_file())
                if new:
                    self.assertEqual(second[512 : 512 + len(self.image)], self.image)
                self.assertEqual((self.root / 'os.ldr').read_bytes(), self.image if at >= publish else manager)
                for path, expected in KEPT.items():
                    self.assertEqual((self.root / 'content' / path).read_bytes(), expected)


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class UninstallRehearsal(UninstallBase):
    """The rehearsal build (xyf-uninstall-rehearsal) runs the uninstall but the stock boot write, then the first
    start: no hands, nothing in the boot partition."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.binary = sim.build(mode=xyf_build.REHEARSAL_MODE)

    @pytest.mark.gate
    def test_menu_rehearsal_skips_the_boot_write_and_ends_in_the_first_start(self):
        entry = self.entry()
        (self.root / 'os.ldr').write_bytes(b'installer')
        self.uninstall_page()
        self.hold_m2()  # from the menu: the USB start is the same job
        self.wait(lambda: self.lines('uninstall: rehearsal: the stock boot write skipped'), 'the write skipped')
        self.wait(lambda: len(self.lines('setup: ended')) == 2, 'the first start again')
        media = self.dir / 'bootpart.bin'  # the boot partition never written (the uninstall writes stock 1.2.1 there)
        self.assertFalse(media.exists() and any(media.read_bytes()))
        self.assertFalse((self.root / 'os.ldr').exists())  # the uninstall's root OS, its retry's while it ran
        self.assertFalse(self.in_os())
        self.connect()
        self.wait(lambda: self.settled() == 'opxy-121', 'OS 1.2.1 the default')
        self.assertEqual(self.entry(), entry)  # the first start put the library's OS 1.2.1 back as it was
        log = (self.root / 'xy-forever/log/menu.txt').read_text()  # the rehearsal's boot carried into the new tree
        self.assertIn(' uninstall: rehearsal: | the stock boot write skipped\n', log)

    @pytest.mark.gate
    def test_host_loop_rehearses_checks_and_puts_settings_back(self):
        """scripts/device/uninstall_rehearsal.py over USB: the uninstall, the first start, its checks; settings.json back."""
        import uninstall_rehearsal

        settings = self.root / 'xy-forever/settings.json'
        settings.write_bytes(native_json.record('xy-forever.settings', {'confirm': False, 'saver': '5'}))
        kept = settings.read_bytes()
        self.dev.t.close()
        self.dev = None
        out = self.dir / 'loops.json'
        with patch.object(uninstall_rehearsal.device_client, 'SIM', None):
            code = uninstall_rehearsal.main(['--sim', self.sim.address, '--json', str(out)])
        self.assertEqual(code, 0, out.read_text() if out.exists() else '')
        (row,) = json.loads(out.read_text())['loops']
        self.assertEqual(row['stages'][-1][1], 'Restarting into OP-XY 1.2.1')
        self.assertEqual(settings.read_bytes(), kept)
