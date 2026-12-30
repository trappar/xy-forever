"""`xyf dev` against the device's own code (clients/python/src/xy_forever/dev_entry.py). A build as Open-XY assembles it (the
synthetic stock image, test_xyf's assembly) is pushed as library entry xyf-dev with its content, then booted once
(menu.converge mode 2): the content switch installs exactly the build's content/ files over the official content; the
default, the state files and the saved inputs stay; a second push of the same build sends no os.ldr again. An Open-XY
build without content boots once with the official content; any other image (kind custom) boots once, and when saved
with --persist (mode 3 takes a user base) on every plain power-on, as given, on whatever content is there. On an OP-XY
whose stock base has no content set an Open-XY build's boot once first makes it (the content set
job: [content], once; a second run skips it); with a build's content installed it goes on with the saved official list (the
job's error 15); content that is not the official set fails with the build's own message. The official set is the seeded content, given by XYF_SIM_OFFICIAL_CONTENT. Needs clang++
and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import os
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import pytest
from sim_base import LIB, UNAVAILABLE, profile_for, stock
from test_sim_adopt import expected_entry
from test_sim_content_set import official_env
from test_sim_content_switch import Switch, content
from test_xyf import assemble

from xy_forever import dev_entry, dev_persist, device_jobs, native_json, package_records, package_store
from xy_forever.common import sha256_hex
from xyf_dev import sim
from xyf_dev.host import xyf_host as host

BUILD = {'op1_factory.json': b'{"catalog": "with mine"}\n', 'display/mine.svg': b'<svg id="mine"/>'}
ENV = 'XYF_SIM_OFFICIAL_CONTENT'
PUSH = r'^xyf dev: pushed xyf-dev: '


def steps(details):
    """The steps a run timed, in order, from its details (--verbose): [push], [content], [boot], total."""
    return [line.split(' ', 1)[0] for line in details if re.match(r'(\[\w+\]|total) \d+\.\d\d s$', line)]


SET = 'xy-forever/firmware/modbase/'
OPEN_XY, USER = dev_entry.KIND_OPEN_XY, dev_entry.KIND_CUSTOM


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
        cls.files = dev_entry.entry_files(cls.image, BUILD, OPEN_XY, needs_os=sha256_hex(cls.stock))
        cls.bare = dev_entry.entry_files(cls.image, {}, OPEN_XY)  # an Open-XY build without content
        cls.user = dev_entry.entry_files(cls.stock, {}, USER)  # any other image: it boots as given

    def xyf_dev(self, files):
        """preflight, then [push], [content] when it says so, [boot], total: (exit code, lines, details)."""
        lines, details = [], []
        kind = package_records.parse(files[package_records.NATIVE])['kind']
        first = dev_entry.preflight(self.dev, needs_os=sha256_hex(self.stock), kind=kind)
        code = dev_entry.run(self.dev, files, lines.append, details.append, content_first=first)
        return code, lines, details

    def no_content_set(self):
        """The stock entry without its content set: no content.sha256, no firmware.version."""
        for name in ('content.sha256', 'firmware.version'):
            (self.root / SET / name).unlink()

    def journal_defaults(self):
        """([(menu.converge mode, its content journal's "default")] of each save (mode 3) or boot once (mode 2) from
        now on, the journal read as the content switch that request started writes it; the patch, to stop).
        The switch runs on by itself and its journal lives about 10 ms of device time: the clock is held from the
        request on and moved 1 ms at a time, the disk looked at after each, until the journal is there."""
        seen, converge, journal = [], device_jobs.converge, self.root / 'xy-forever/job.json'

        def spy(dev, mode, *args, **kwargs):
            if mode not in (dev_persist.SAVE, device_jobs.ONCE):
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

        patch = mock.patch.object(device_jobs, 'converge', spy)
        patch.start()
        self.addCleanup(patch.stop)
        return seen, patch

    def wait_os(self, previous=-1):
        def running():
            status = self.sim.status()
            return status['power_ons'] > previous and status['a'] == status['b'] == 'os'

        self.sim.until(running, 'both processors in the OS')

    @pytest.mark.gate
    def test_persist_then_trial_then_plain_start_and_rollback(self):
        saved = dev_persist.BUILDS[0]
        lines = []
        journals, spying = self.journal_defaults()
        self.assertEqual(dev_persist.run(self.dev, self.image, BUILD, OPEN_XY, lines.append), 0, lines)
        self.assertEqual(journals, [(dev_persist.SAVE, True)])  # a save's content journal sets the default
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
            self.assertEqual(native_json.config_read(config)['desired']['base'], saved)

        cold_start()
        self.menu_again()
        self.assertEqual(self.default(), saved)
        self.assertEqual(self.xyf_dev(self.bare)[0], 0)
        self.assertEqual(journals[1:], [(device_jobs.ONCE, False)])  # a trial's (a boot once) never does
        spying.stop()
        self.wait_os()
        self.assertEqual(content(self.root), self.official)
        cold_start()
        self.menu_again()
        self.assertEqual(self.default(), saved)
        # Select the retained stock image again by id, using the same saved-base operation.
        with package_store.Session(self.dev, sweep=False) as session:
            self.assertEqual(dev_persist.default(session), saved)
            leftover = self.root / 'xy-forever/tmp/pkg-old'  # removed after the session: storage is open for writing
            leftover.mkdir()
            for name in 'abc':
                (leftover / name).touch()
        self.sim.until(lambda: self.sim.status()['rw_open'], 'the cleanup')
        self.assertEqual(
            dev_persist.save(self.dev, self.base, session.token, lines.append), (True, 'startup change finished')
        )
        self.assertEqual(self.default(), self.base)
        self.assertEqual(content(self.root), self.official)
        self.assertEqual((self.root / LIB / saved / 'os.ldr').read_bytes(), self.image)

    @pytest.mark.gate
    def test_persist_a_user_image_boots_as_given(self):
        """Mode 3 saves a user base; the save and every plain power-on after it leave content/ as it is: a changed file
        stays changed (the catalog too, never in doubt), and the content state record is not rewritten."""
        sample = self.root / 'content' / 'samples/kick/one.wav'
        sample.write_bytes(sample.read_bytes() + b'!')
        (self.root / 'content/op1_factory.json').write_bytes(b'{"catalog": "another tool"}\n')
        record = self.root / dev_entry.CONTENT_STATE[len('/yaffs2/') :]
        found, state = content(self.root), record.exists() and record.read_bytes()  # none: official
        lines = []
        self.assertEqual(dev_persist.run(self.dev, self.stock, {}, USER, lines.append), 0, lines)
        self.assertRegex(lines[2], r'^xyf dev: xyf-keep-a selected for startup: it boots as given')
        self.wait_os()
        self.assertEqual(content(self.root), found)
        previous = self.sim.status()['power_ons']
        self.sim.control('power plain')
        self.wait_os(previous)
        self.assertEqual(content(self.root), found)
        self.assertEqual(record.exists() and record.read_bytes(), state)
        self.assertNotIn('op1_factory.json changed', self.sim.log.read_text(errors='replace'))
        self.menu_again()
        self.assertEqual(self.default(), dev_persist.BUILDS[0])

    ALWAYS = native_json.record(native_json.SETTINGS_SCHEMA, {'power_on': 'always'})

    def prepare(self, root):
        """settings.json as the test names it, in place at power-on (the menu reads it once)."""
        if self._testMethodName == 'test_persist_leaves_menu_at_power_on':
            (root / 'xy-forever/settings.json').write_bytes(self.ALWAYS)

    @pytest.mark.gate
    def test_persist_leaves_menu_at_power_on(self):
        """A save never changes settings: Menu at power-on set to Always stays Always, saved or not."""
        (slot, token, _), _ = dev_persist.stage(self.dev, self.image, BUILD, OPEN_XY)
        self.assertEqual(dev_persist.save(self.dev, slot, token, lambda line: None), (True, 'startup change finished'))
        self.sim.advance(2000)  # past settings' quiet_ms: a change would be written now
        self.sim.settle()
        self.assertEqual((self.root / 'xy-forever/settings.json').read_bytes(), self.ALWAYS)
        self.assertTrue(dev_persist.menu_always(self.dev))
        self.assertEqual(self.default(), slot)

    @pytest.mark.gate
    def test_saving_another_firmware_leaves_no_pending_undo(self):
        lines = []
        self.assertEqual(dev_persist.run(self.dev, self.image, BUILD, OPEN_XY, lines.append), 0, lines)
        self.wait_os()

        self.menu_again()  # save a different firmware
        self.assertEqual(dev_persist.run(self.dev, self.stock, {}, USER, lines.append), 0, lines)
        self.wait_os()
        start = len(self.sim.log.read_bytes())
        self.menu_again()
        self.assertEqual(self.default(), dev_persist.BUILDS[1])
        self.sim.advance(1000)
        log = self.sim.log.read_bytes()[start:].decode(errors='replace')
        changes = [line.split('] menu: changes ', 1)[1] for line in log.splitlines() if '] menu: changes ' in line]
        self.assertEqual(changes[-1], 'No changes:')

    @pytest.mark.gate
    def test_stage_replaced_before_save_is_refused(self):
        (slot, token, _), _ = dev_persist.stage(self.dev, self.image, BUILD, OPEN_XY)
        (other, latest, _), _ = dev_persist.stage(self.dev, self.stock, {}, USER)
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
    def test_interrupted_staging_keeps_the_selection(self):
        from unittest import mock

        saved = (self.root / 'xy-forever/state-a.json').read_bytes()
        with mock.patch.object(package_store.Session, 'rename', side_effect=OSError('cut during staging')):
            lines = []
            self.assertEqual(dev_persist.run(self.dev, self.image, BUILD, OPEN_XY, lines.append), 1)
        self.assertEqual((self.root / 'xy-forever/state-a.json').read_bytes(), saved)
        self.assertEqual(self.default(), self.base)
        self.assertEqual(content(self.root), self.official)
        self.assertFalse((self.root / LIB / dev_persist.BUILDS[0]).exists())

    @pytest.mark.gate  # a simulator chain: a push, a content switch, a boot, a second push
    def test_push_and_boot_once(self):
        slots = {p: (self.root / 'xy-forever' / p).read_bytes() for p in ('state-a.json',)}
        code, lines, details = self.xyf_dev(self.files)
        self.assertEqual(code, 0, lines + details)
        self.assertRegex(lines[0], PUSH + r'open-xy, os\.ldr \d+ KB, 2 of 2 content files sent$')
        self.assertRegex(lines[1], r'^xyf dev: xyf-dev started once; the next plain start goes back')
        self.assertEqual(steps(details), ['[push]', '[boot]', 'total'])
        self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})
        self.assertIn('"entry":"xyf-dev"', self.record())
        self.assertEqual((self.root / LIB / 'xyf-dev' / 'os.ldr').read_bytes(), self.image)
        self.assertEqual({p: (self.root / 'xy-forever' / p).read_bytes() for p in slots}, slots)

        self.menu_again()
        library = sorted(p.name for p in (self.root / LIB).iterdir())
        named = dev_entry.entry_files(self.image, BUILD, OPEN_XY, needs_os=sha256_hex(self.stock), name='With Morph32')
        code, lines, _ = self.xyf_dev(named)  # the same build under a name: the entry is renamed, nothing added
        self.assertEqual(code, 0, lines)
        self.assertRegex(lines[0], r'open-xy, os\.ldr unchanged, 2 of 2 content files sent$')
        self.assertEqual(sorted(p.name for p in (self.root / LIB).iterdir()), library)
        manifest = (self.root / LIB / 'xyf-dev' / package_records.NATIVE).read_bytes()
        self.assertEqual(package_records.parse(manifest)['name'], 'With Morph32')

    @pytest.mark.gate
    def test_a_push_looks_up_only_its_own_blobs(self):
        """A push never lists the blob store, which holds a sound pack's files too (1,759 of them took 52 s, twice a
        push). What the replaced entry alone referenced is still collected."""
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(exist_ok=True)
        before = {p.name for p in blobs.iterdir()}
        added = {hashlib.sha256(data).hexdigest() for data in BUILD.values()} - before
        self.assertTrue(added)
        listed, call = [], self.dev.call

        def spy(kind, payload=b'', timeout=5.0, **copies):
            if kind == host.P.LIST_DIR:
                listed.append(payload.split(b'\0')[0].decode())
            return call(kind, payload, timeout, **copies)

        with mock.patch.object(self.dev, 'call', spy):
            dev_entry.push(self.dev, self.files)
            self.assertEqual({p.name for p in blobs.iterdir()}, before | added)
            dev_entry.push(self.dev, self.user)
        self.assertEqual({p.name for p in blobs.iterdir()}, before)
        self.assertIn(package_store.LIBRARY, listed)
        self.assertNotIn(package_store.BLOBS, listed)

    @pytest.mark.gate  # a simulator chain: a push, the boot once
    def test_a_user_image_boots_as_given(self):
        """Not an Open-XY build: no content set first, even when the stock base has none, and no content switch:
        the content an Open-XY build left stays."""
        self.assertEqual(self.xyf_dev(self.files)[0], 0)
        self.menu_again()
        self.no_content_set()
        found = content(self.root)
        self.assertEqual(found[0], {**self.official[0], **BUILD})
        code, lines, details = self.xyf_dev(self.user)
        self.assertEqual(code, 0, lines)
        self.assertRegex(lines[0], PUSH + r'custom, os\.ldr \d+ KB, boots as given: no content, packs or mods$')
        self.assertEqual(steps(details), ['[push]', '[boot]', 'total'])
        self.assertEqual(content(self.root), found)
        self.assertFalse((self.root / SET / 'content.sha256').exists())

    def migrated(self):
        """As once an OP-XY .tfw was installed: every official file is a link to its blob, managed.sha256 lists them."""
        self.sim.settle()
        blobs, saved = self.root / 'xy-forever/blobs', self.root / 'xy-forever/content-official'
        blobs.mkdir(exist_ok=True)
        saved.mkdir(exist_ok=True)
        for line in self.official_text.splitlines():
            sha, rel = line.split('  ')
            blob, live = blobs / sha, self.root / 'content' / rel
            if not blob.exists():
                blob.write_bytes(live.read_bytes())
                blob.chmod(0o444)
            live.unlink()
            os.link(blob, live)
        for name in ('managed.sha256', 'content.sha256'):
            (saved / name).write_text(self.official_text)
        (saved / 'op1_factory.json').write_bytes(self.official[0]['op1_factory.json'])

    @pytest.mark.gate  # a simulator chain: a boot once with content, a push over it, a switch
    def test_replacing_a_build_leaves_none_of_its_content(self):
        """The switch away removes a file only when it is still its blob: a push that replaces the build whose content
        is installed keeps those blobs."""
        self.migrated()
        self.assertEqual(self.xyf_dev(self.files)[0], 0)
        self.menu_again()
        dev_entry.push(self.dev, self.user)
        self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})
        code, ended = self.switch(self.base)
        self.assertEqual((code, ended and ended['error']), (host.P.ids.S_STARTED, 0), ended)
        self.assertEqual(content(self.root), self.official)

    @pytest.mark.gate  # a simulator chain: the content set, a switch, a boot; again without the content set
    def test_an_op_xy_without_a_content_set(self):
        self.no_content_set()
        code, lines, details = self.xyf_dev(self.files)
        self.assertEqual(code, 0, lines + details)
        self.assertEqual(steps(details), ['[push]', '[content]', '[boot]', 'total'])
        self.assertRegex(lines[1], r'^xyf dev: recorded the 1\.2\.1 content \(once\)$')
        self.assertEqual((self.root / SET / 'content.sha256').read_bytes(), self.listed)
        self.assertEqual((self.root / SET / 'firmware.version').read_bytes(), b'1.2.1+0\n')
        self.assertEqual(content(self.root)[0], {**self.official[0], **BUILD})

        self.menu_again()  # later runs skip it
        code, lines, details = self.xyf_dev(self.bare)
        self.assertEqual(code, 0, lines)
        self.assertEqual(steps(details), ['[push]', '[boot]', 'total'])
        self.assertEqual(content(self.root), self.official)

    @pytest.mark.gate  # a simulator chain: a boot once with content, then one without the content set
    def test_build_content_installed_and_no_content_set(self):
        self.assertEqual(self.xyf_dev(self.files)[0], 0)
        self.menu_again()
        self.no_content_set()  # the job refuses (15: not the official state); the switch uses the saved official list
        code, lines, details = self.xyf_dev(self.bare)
        self.assertEqual(code, 0, lines + details)
        self.assertEqual(steps(details), ['[push]', '[boot]', 'total'])
        self.assertEqual(content(self.root), self.official)
        self.assertFalse((self.root / SET / 'content.sha256').exists())

    @pytest.mark.gate  # a simulator chain: the content set as found, a switch, a boot
    def test_changed_content_boots_as_found(self):
        """A changed official file no longer refuses: the set records it as found and the boot keeps it."""
        self.no_content_set()
        sample = self.root / 'content' / 'samples/kick/one.wav'
        changed = sample.read_bytes() + b'!'
        sample.write_bytes(changed)
        code, lines, details = self.xyf_dev(self.files)
        self.assertEqual(code, 0, lines + details)
        self.assertEqual(steps(details), ['[push]', '[content]', '[boot]', 'total'])
        self.assertEqual(content(self.root)[0], {**self.official[0], 'samples/kick/one.wav': changed, **BUILD})


if __name__ == '__main__':
    unittest.main()
