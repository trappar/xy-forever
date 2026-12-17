"""`xyf dev` against the device's own code (xy_forever/dev_entry.py, #284). A build as Open-XY assembles it (the
synthetic stock image, test_xyf's assembly) is pushed as library entry xyf-dev with its content, then booted once
(menu.converge mode 2): the content switch installs exactly the build's content/ files over the official content; the
default, the state files and the saved inputs stay; a second push of the same build sends no os.ldr again. A custom
image without content boots once with the official content. On an OP-XY that never saved mods (the stock base has no
content set) the boot once first makes it (#183's job: [content], once; a second run skips it); with mods' content
installed it goes on with the saved official list (the job's error 15); content that is not the official set fails
with the build's own message. The official set is the seeded content, given by XYF_SIM_OFFICIAL_CONTENT. Needs clang++
and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import pytest
from test_modpatch import profile_for, stock
from test_sim_adopt import expected_entry
from test_sim_content_set import official_env
from test_sim_content_switch import Switch, content
from test_sim_mod_job import LIB, UNAVAILABLE
from test_xyf import assemble

from xy_forever import dev_entry, dev_persist, moddev, native_json, package_store, sim
from xy_forever import xyf_host as host

BUILD = {'op1_factory.json': b'{"catalog": "with mine"}\n', 'display/mine.svg': b'<svg id="mine"/>'}
ENV = 'XYF_SIM_OFFICIAL_CONTENT'
PUSH = r'^\[push\] \d+\.\d\d s: xyf-dev: '
SET = 'xy-forever/firmware/modbase/'


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class DevEntry(Switch, unittest.TestCase):
    base = 'modbase'

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-simdev-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.stock = stock()
        cls.seeded = sim.seed(cls.work / 'seed')
        entry = cls.seeded / LIB / cls.base
        entry.mkdir(parents=True)
        for name, data in expected_entry(cls.stock).items():  # the stock entry as the adoption writes it
            (entry / name).write_bytes(data)
        (cls.seeded / 'xy-forever/state-a.json').write_bytes(sim.slot_text(cls.base, 2))  # the base is the default
        cls.seed_content()
        (entry / 'firmware.version').write_bytes(b'1.2.1+0\n')
        files = {p: b for p, b in cls.official[0].items() if not p.startswith('dlc/')}
        listed = ''.join('%s  %s\n' % (hashlib.sha256(files[p]).hexdigest(), p) for p in sorted(files)).encode()
        before = os.environ.get(ENV)
        os.environ[ENV] = official_env(files)
        cls.addClassCleanup(lambda: os.environ.pop(ENV) if before is None else os.environ.update({ENV: before}))
        cls.listed = listed
        cls.runs = 0
        cls.image = assemble(cls.stock, profile_for(cls.stock))
        cls.files = dev_entry.entry_files(cls.image, BUILD, dev_entry.OPEN_XY, needs_os=dev_entry.sha256(cls.stock))

    def xyf_dev(self, files, kind=dev_entry.CUSTOM):
        """preflight, then [push], [content] when it says so, [boot], total: (exit code, lines, details)."""
        lines, details = [], []
        first = dev_entry.preflight(self.dev, needs_os=dev_entry.sha256(self.stock))
        code = dev_entry.run(self.dev, files, lines.append, details.append, kind, content_first=first)
        return code, lines, details

    def no_content_set(self):
        """The stock entry as an OP-XY that never saved mods has it: no content.sha256, no firmware.version."""
        for name in ('content.sha256', 'firmware.version'):
            (self.root / SET / name).unlink()

    def menu_again(self):
        """PLAY at power-on: the menu again, as for the next xyf dev."""
        self.dev.t.close()
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)
        self.sim.settle()

    def journal_defaults(self):
        """([(menu.converge mode, its content journal's "default")] of each save (mode 3) or boot once (mode 2) from
        now on, the journal read as the content switch that request started writes it (#438); the patch, to stop).
        The switch runs on by itself and its journal lives about 10 ms of device time: the clock is held from the
        request on and moved 1 ms at a time, the disk looked at after each, until the journal is there."""
        seen, converge, journal = [], moddev.converge, self.root / 'xy-forever/job.json'

        def spy(dev, mode, *args, **kwargs):
            if mode not in (dev_persist.SAVE, moddev.ONCE):
                return converge(dev, mode, *args, **kwargs)
            self.sim.set('hold_clock', 1)
            try:
                answer = converge(dev, mode, *args, **kwargs)
                if answer[0] == 0:
                    for _ in range(1000):
                        if journal.exists():
                            break
                        self.sim.advance(1)
                    else:
                        self.fail('no content journal within 1 s of device time: %s' % self.sim.status())
                    seen.append((mode, native_json.parse(journal.read_bytes(), native_json.JOB_SCHEMA)['default']))
            finally:
                self.sim.set('hold_clock', 0)
            return answer

        patch = mock.patch.object(moddev, 'converge', spy)
        patch.start()
        self.addCleanup(patch.stop)
        return seen, patch

    def wait_os(self, previous=-1):
        def running():
            status = self.sim.status()
            return status['power_ons'] > previous and status['a'] == status['b'] == 'os'

        self.sim.until(running, 'both processors in the OS')

    @pytest.mark.gate
    @pytest.mark.uses('sim/')
    def test_persist_then_trial_then_plain_start_and_rollback(self):
        saved = dev_persist.BUILDS[0]
        lines = []
        journals, spying = self.journal_defaults()
        self.assertEqual(dev_persist.run(self.dev, self.image, BUILD, dev_entry.OPEN_XY, lines.append), 0, lines)
        self.assertEqual(journals, [(dev_persist.SAVE, True)])  # #438: a save's content journal sets the default
        self.wait_os()
        self.assertIn('"entry":"%s"' % saved, self.record())
        self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})

        def cold_start():
            previous = self.sim.status()['power_ons']
            self.sim.control('power plain')
            self.wait_os(previous)
            self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})
            self.assertIn('"entry":"%s"' % saved, self.record())
            config = (self.root / 'xy-forever/config.json').read_bytes()
            self.assertIn(('base=%s\n' % saved).encode(), native_json.config_text(config))

        cold_start()
        self.menu_again()
        self.assertEqual(self.default(), saved)
        self.assertEqual(self.xyf_dev(dev_entry.entry_files(self.stock, {}))[0], 0)
        self.assertEqual(journals[1:], [(moddev.ONCE, False)])  # a trial's (a boot once) never does
        spying.stop()
        self.wait_os()
        self.assertEqual(content(self.root), self.official)
        cold_start()
        self.menu_again()
        self.assertEqual(self.default(), saved)
        # Select the retained stock image again by id, using the same saved-base operation.
        with package_store.Session(self.dev, sweep=False) as session:
            self.assertEqual(dev_persist.default(session), saved)
        self.assertEqual(
            dev_persist.save(self.dev, self.base, session.token, lines.append), (True, 'startup change finished')
        )
        self.assertEqual(self.default(), self.base)
        self.assertEqual(content(self.root), self.official)
        self.assertEqual((self.root / LIB / saved / 'os.ldr').read_bytes(), self.image)

    ALWAYS = native_json.record(native_json.SETTINGS_SCHEMA, {'power_on': 'always'})

    def prepare(self, root):
        """settings.json as the test names it, in place at power-on (the menu reads it once)."""
        if self._testMethodName == 'test_persist_leaves_menu_at_power_on':
            (root / 'xy-forever/settings.json').write_bytes(self.ALWAYS)

    @pytest.mark.gate
    @pytest.mark.uses('sim/')
    def test_persist_leaves_menu_at_power_on(self):
        """A save never changes settings: Menu at power-on set to Always stays Always, saved or not."""
        (slot, token), _ = dev_persist.stage(self.dev, self.image, BUILD, dev_entry.OPEN_XY)
        self.assertEqual(dev_persist.save(self.dev, slot, token, lambda line: None), (True, 'startup change finished'))
        self.sim.advance(2000)  # past settings' quiet_ms: a change would be written now
        self.sim.settle()
        self.assertEqual((self.root / 'xy-forever/settings.json').read_bytes(), self.ALWAYS)
        self.assertTrue(dev_persist.menu_always(self.dev))
        self.assertEqual(self.default(), slot)

    @pytest.mark.gate
    @pytest.mark.uses('sim/')
    def test_saved_firmware_with_mods_off_has_no_pending_undo(self):
        lines = []
        self.assertEqual(dev_persist.run(self.dev, self.image, BUILD, dev_entry.OPEN_XY, lines.append), 0, lines)
        self.wait_os()
        applied = self.root / 'xy-forever/applied.json'
        prior = applied.read_bytes()
        self.assertIn(('base=%s\n' % dev_persist.BUILDS[0]).encode(), native_json.config_text(prior))

        # A mods-off update preserves the old mod setup. Save a different firmware on that build.
        self.sim.set('mods', 1)
        previous = self.sim.status()['power_ons']
        self.sim.control('power plain')
        self.wait_os(previous)
        self.menu_again()
        self.assertEqual(dev_persist.run(self.dev, self.stock, {}, dev_entry.CUSTOM, lines.append), 0, lines)
        self.wait_os()
        start = len(self.sim.log.read_bytes())
        self.menu_again()
        self.assertEqual(self.default(), dev_persist.BUILDS[1])
        self.assertEqual(applied.read_bytes(), prior)
        self.sim.advance(1000)
        log = self.sim.log.read_bytes()[start:].decode(errors='replace')
        changes = [line.split('] menu: changes ', 1)[1] for line in log.splitlines() if '] menu: changes ' in line]
        self.assertEqual(changes[-1], 'No changes:')

    @pytest.mark.gate
    @pytest.mark.uses('sim/')
    def test_stage_replaced_before_save_is_refused(self):
        (slot, token), _ = dev_persist.stage(self.dev, self.image, BUILD, dev_entry.OPEN_XY)
        (other, latest), _ = dev_persist.stage(self.dev, self.stock, {}, dev_entry.CUSTOM)
        self.assertEqual(slot, other)
        self.assertFalse(dev_persist.save(self.dev, slot, token, lambda line: None)[0])
        # A raw file RPC can replace a verified image without opening a package session.
        path = package_store.LIBRARY + '/' + slot + '/os.ldr'
        self.assertEqual(self.dev.stage(self.image), 0)
        self.assertEqual(self.dev.file_write(path, hashlib.sha256(self.image).digest(), 60.0)[0], 0)
        self.assertFalse(dev_persist.save(self.dev, slot, latest, lambda line: None)[0])
        self.assertEqual(self.default(), self.base)
        self.assertEqual(content(self.root), self.official)

    @pytest.mark.gate
    @pytest.mark.uses('sim/')
    def test_interrupted_staging_keeps_the_selection(self):
        from unittest import mock

        saved = (self.root / 'xy-forever/state-a.json').read_bytes()
        with mock.patch.object(package_store.Session, 'rename', side_effect=OSError('cut during staging')):
            lines = []
            self.assertEqual(dev_persist.run(self.dev, self.image, BUILD, dev_entry.OPEN_XY, lines.append), 1)
        self.assertEqual((self.root / 'xy-forever/state-a.json').read_bytes(), saved)
        self.assertEqual(self.default(), self.base)
        self.assertEqual(content(self.root), self.official)
        self.assertFalse((self.root / LIB / dev_persist.BUILDS[0]).exists())

    @pytest.mark.gate  # a simulator chain: a push, a content switch, a boot, a second push
    @pytest.mark.uses('sim/')
    def test_push_and_boot_once(self):
        slots = {p: (self.root / 'xy-forever' / p).read_bytes() for p in ('state-a.json',)}
        code, lines, details = self.xyf_dev(self.files, dev_entry.OPEN_XY)
        self.assertEqual(code, 0, lines + details)
        self.assertRegex(lines[0], PUSH + r'Open-XY build on 1\.2\.1, os\.ldr \d+ KB, 2 of 2 content files sent$')
        self.assertRegex(lines[1], r'^\[boot\] \d+\.\d\d s: xyf-dev started once; the next plain start goes back')
        self.assertRegex(lines[2], r'^total \d+\.\d\d s$')
        self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})
        self.assertIn('"entry":"xyf-dev"', self.record())
        self.assertEqual((self.root / LIB / 'xyf-dev' / 'os.ldr').read_bytes(), self.image)
        self.assertEqual({p: (self.root / 'xy-forever' / p).read_bytes() for p in slots}, slots)

        self.menu_again()
        code, lines, _ = self.xyf_dev(self.files, dev_entry.OPEN_XY)
        self.assertEqual(code, 0, lines)
        self.assertRegex(lines[0], r'Open-XY build on 1\.2\.1, os\.ldr unchanged, 2 of 2 content files sent$')

    @pytest.mark.gate
    @pytest.mark.uses('sim/')
    def test_a_push_looks_up_only_its_own_blobs(self):
        """A push never lists the blob store, which holds a sound pack's files too (1,759 of them took 52 s, twice a
        push). What the replaced entry alone referenced is still collected."""
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(exist_ok=True)
        before = {p.name for p in blobs.iterdir()}
        added = {hashlib.sha256(data).hexdigest() for data in BUILD.values()} - before
        self.assertTrue(added)
        listed, call = [], self.dev.call

        def spy(kind, payload=b'', timeout=5.0):
            if kind == host.P.LIST_DIR:
                listed.append(payload.split(b'\0')[0].decode())
            return call(kind, payload, timeout)

        with mock.patch.object(self.dev, 'call', spy):
            dev_entry.push(self.dev, self.files)
            self.assertEqual({p.name for p in blobs.iterdir()}, before | added)
            dev_entry.push(self.dev, dev_entry.entry_files(self.stock, {}))
        self.assertEqual({p.name for p in blobs.iterdir()}, before)
        self.assertIn(package_store.LIBRARY, listed)
        self.assertNotIn(package_store.BLOBS, listed)

    @pytest.mark.gate  # a simulator chain: a push, the boot once
    @pytest.mark.uses('sim/')
    def test_a_custom_image_without_content(self):
        code, lines, _ = self.xyf_dev(dev_entry.entry_files(self.stock, {}))
        self.assertEqual(code, 0, lines)
        self.assertRegex(lines[0], PUSH + r'custom image, os\.ldr \d+ KB, the official content$')
        self.assertRegex(lines[1], r'^\[boot\] \d+\.\d\d s: xyf-dev started once')
        self.assertEqual(content(self.root), self.official)

    @pytest.mark.gate  # a simulator chain: the content set, a switch, a boot; again without the content set
    @pytest.mark.uses('sim/')
    def test_an_op_xy_that_never_saved_mods(self):
        self.no_content_set()
        code, lines, details = self.xyf_dev(self.files, dev_entry.OPEN_XY)
        self.assertEqual(code, 0, lines + details)
        self.assertEqual([line.split(' ', 1)[0] for line in lines], ['[push]', '[content]', '[boot]', 'total'])
        self.assertRegex(lines[1], r'^\[content\] \d+\.\d\d s: recorded the 1\.2\.1 content \(once\)$')
        self.assertEqual((self.root / SET / 'content.sha256').read_bytes(), self.listed)
        self.assertEqual((self.root / SET / 'firmware.version').read_bytes(), b'1.2.1+0\n')
        self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})

        self.menu_again()  # later runs skip it
        code, lines, _ = self.xyf_dev(dev_entry.entry_files(self.stock, {}))
        self.assertEqual(code, 0, lines)
        self.assertEqual([line.split(' ', 1)[0] for line in lines], ['[push]', '[boot]', 'total'])
        self.assertEqual(content(self.root), self.official)

    @pytest.mark.gate  # a simulator chain: a boot once with content, then one without the content set
    @pytest.mark.uses('sim/')
    def test_mods_content_installed_and_no_content_set(self):
        self.assertEqual(self.xyf_dev(self.files, dev_entry.OPEN_XY)[0], 0)
        self.menu_again()
        self.no_content_set()  # the job refuses (15: not the official state); the switch uses the saved official list
        code, lines, details = self.xyf_dev(dev_entry.entry_files(self.stock, {}))
        self.assertEqual(code, 0, lines + details)
        self.assertEqual([line.split(' ', 1)[0] for line in lines], ['[push]', '[boot]', 'total'])
        self.assertEqual(content(self.root), self.official)
        self.assertFalse((self.root / SET / 'content.sha256').exists())

    @pytest.mark.gate  # a simulator chain: the content set as found, a switch, a boot
    @pytest.mark.uses('sim/')
    def test_changed_content_boots_as_found(self):
        """#407: a changed official file no longer refuses: the set records it as found and the boot keeps it."""
        self.no_content_set()
        sample = self.root / 'content' / 'samples/kick/one.wav'
        changed = sample.read_bytes() + b'!'
        sample.write_bytes(changed)
        code, lines, details = self.xyf_dev(self.files, dev_entry.OPEN_XY)
        self.assertEqual(code, 0, lines + details)
        self.assertEqual([line.split(' ', 1)[0] for line in lines], ['[push]', '[content]', '[boot]', 'total'])
        self.assertEqual(content(self.root)[0], {**self.official[0], 'samples/kick/one.wav': changed, **BUILD})


if __name__ == '__main__':
    unittest.main()
