"""In the simulator: converging at power-on (#197, step B). Every convergence stores /yaffs2/xy-forever/converged.json:
the SHA-256 of the selected configuration record and the default it converged to. A plain power-on whose fingerprint
matches, with nothing in doubt, boots the default with no menu, no progress screen, no USB and no write, as fast as a
plain boot ever did. Saved inputs changed and then the power lost (a flip saved, never applied), a fingerprint missing
(the first boot after an install: the converge reads the real state, so a slot that no longer holds what the record
says is built again) and an open journal each make the plain power-on converge on the progress screen first (the menu's
own journal replay included), store the fingerprint and boot; so does a catalog another tool wrote (#507). PLAY held at
power-on only opens the menu. Synthetic
packages (test_sim_config). Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import shutil
import unittest

import pytest
import test_sim_mod_job as J
import test_sim_xyf_dev as XD
from test_modpatch import CATALOG
from test_sim_config import ConfigBase
from test_sim_content_set import open_xy
from test_sim_content_switch import Switch, content
from test_sim_job_recovery import JOURNAL, intent

from xy_forever import bounds, dev_persist

CONVERGE = 'menu: power-on converge: doubt '  # sim/devices.cpp, as key_ui.cpp
CATALOG_CHANGED = 256  # #507: xyf_converge.hpp doubt_catalog
SAVED = 'xy-forever/content-official'


@unittest.skipIf(J.UNAVAILABLE, J.UNAVAILABLE)
class PowerOn(ConfigBase, unittest.TestCase):
    def counts(self):
        return {k: len(self.lines(k)) for k in (CONVERGE, 'menu (home)', 'progress: job=', 'menu: boots the default ')}

    def plain(self):
        """A power cycle without PLAY; returns the counts before it and the device time it took to reach the OS."""
        before = self.counts()
        self.mark = len(self.lines('menu: boots the default ')), len(self.lines('menu: save failed: '))
        status = self.sim.status()
        ons, start, link = status['power_ons'], status['clock_ms'], (status['to_a'], status['to_b'])
        self.sim.control('power plain')

        def booted():
            s = self.sim.status()
            return s['power_ons'] > ons and s['a'] == 'os' and s['b'] == 'os'

        self.wait_log(booted, 'both in the OS', bounds.WAIT_S)
        status = self.sim.status()
        self.messages = status['to_a'] - link[0], status['to_b'] - link[1]  # link messages relayed for the boot
        return before, status['clock_ms'] - start

    def converged(self, before, doubt):
        """The plain power-on converged on the progress screen (never the home menu's rows), then booted: its entry."""
        self.assertEqual(self.lines(CONVERGE)[before[CONVERGE] :], [str(doubt)])
        shown = self.progress()[before['progress: job='] :]
        self.assertTrue(shown, 'no progress screen')
        self.assertEqual(
            {(p['title'], p['screen'], p['row'], p['mods']) for p in shown}, {('Checking the saved setup', 0, 0, 0)}
        )
        self.assertEqual(len(self.lines('menu: boots the default ')), before['menu: boots the default '] + 1)
        return self.lines('menu: boots the default ')[-1]

    # -- the tests ---------------------------------------------------------------------------------

    @pytest.mark.sim
    def test_an_open_job_converges_through_the_journal_replay(self):
        """Kept: Power-on with an open job converges through the replay; a boot once's journal goes back to the
        previous entry and never becomes the default (#406)."""
        a = self.first_save()
        (self.root / JOURNAL).write_bytes(intent(self.root, a, self.base))  # a switch to a, cut before its cleanup
        before, _ = self.plain()
        self.assertEqual(self.converged(before, 2), a)
        self.assertFalse((self.root / JOURNAL).exists())
        self.assertFalse((self.root / 'xy-forever/job.json.old').exists())
        self.saved_as(a, ['alpha'])
        self.plain_boots_without_writing(a)
        # a boot once of the base that outlived its switch (its journal not ended): the slots stay as they are
        slots = {p.name: p.read_bytes() for p in (self.root / 'xy-forever').glob('state-?.json')}
        (self.root / JOURNAL).write_bytes(intent(self.root, self.base, a, default=False))
        before, _ = self.plain()
        self.assertEqual(self.converged(before, 2), a)
        self.assertEqual({p.name: p.read_bytes() for p in (self.root / 'xy-forever').glob('state-?.json')}, slots)
        self.assertFalse((self.root / JOURNAL).exists())
        self.saved_as(a, ['alpha'])


@unittest.skipIf(J.UNAVAILABLE, J.UNAVAILABLE)
class CatalogChanged(Switch, unittest.TestCase):
    """#507: another tool wrote /yaffs2/content/op1_factory.json (open-xy.com's install does). A plain power-on puts the
    default's own catalog back: an Open-XY build's from its entry, the official one from XY Forever's saved copy. That
    catalog is never saved as official. xyf dev's fixture (test_sim_xyf_dev): the stock base the default, its content
    set, the official content."""

    base = 'modbase'
    setUpClass = classmethod(XD.DevEntry.setUpClass.__func__)
    wait_os = XD.DevEntry.wait_os
    menu_again = XD.DevEntry.menu_again

    def plain(self):
        previous = self.sim.status()['power_ons']
        self.sim.control('power plain')
        self.wait_os(previous)

    def converges(self):
        """Each plain power-on's doubt that converged; the catalog's named in words."""
        log = self.sim.log.read_text(errors='replace').splitlines()
        lines = [line.split(CONVERGE, 1)[1] for line in log if CONVERGE in line]
        for line in lines:
            named = line.endswith(' (op1_factory.json changed)')
            self.assertEqual(bool(int(line.split()[0]) & CATALOG_CHANGED), named, line)
        return [int(line.split()[0]) for line in lines]

    def snapshot(self):
        return {p.relative_to(self.root).as_posix(): p.read_bytes() for p in self.root.rglob('*') if p.is_file()}

    def plain_writes_nothing(self):
        """The control: nothing changed since, so the next plain power-on converges nothing and writes nothing."""
        before, seen = self.snapshot(), len(self.converges())
        self.plain()
        self.assertEqual(len(self.converges()), seen)
        self.assertEqual(self.snapshot(), before)

    def live_catalog(self):
        return (self.root / 'content/op1_factory.json').read_bytes()

    @pytest.mark.gate  # a simulator chain: a save, two plain power-ons
    @pytest.mark.uses('sim/')
    def test_an_open_xy_default_gets_its_catalog_back(self):
        lines = []
        self.assertEqual(dev_persist.run(self.dev, self.image, XD.BUILD, XD.OPEN_XY, lines.append), 0, lines)
        self.wait_os()
        own = content(self.root)
        self.assertEqual(own[0]['op1_factory.json'], XD.BUILD['op1_factory.json'])
        (self.root / 'content/op1_factory.json').write_bytes(open_xy())
        self.plain()
        self.assertEqual(self.converges(), [CATALOG_CHANGED])  # the catalog alone: the save left its fingerprint
        self.assertEqual(content(self.root), own)
        self.assertIn('"entry":"%s"' % dev_persist.BUILDS[0], self.record())
        self.plain_writes_nothing()

    def saved(self):
        """XY Forever's official copy: (its catalog, its list), None when there is none."""
        saved = self.root / SAVED
        if not (saved / 'op1_factory.json').exists():
            return None
        return (saved / 'op1_factory.json').read_bytes(), (saved / 'content.sha256').read_bytes()

    @pytest.mark.gate  # a simulator chain: the menu, two plain power-ons, a save, a save back
    @pytest.mark.uses('sim/')
    def test_the_stock_default_gets_the_official_catalog_back(self):
        """An older install (a content set, no saved copy): the menu's start saves the copy from the official state.
        Then a plain power-on puts it back over another tool's catalog, and the switch away keeps it as official."""
        official = CATALOG, self.official_text.encode()
        shutil.rmtree(self.root / SAVED, ignore_errors=True)
        self.menu_again()
        self.assertEqual(self.saved(), official)
        (self.root / 'content/op1_factory.json').write_bytes(b'{"catalog": "another tool"}\n')  # never put back
        self.plain()
        self.assertEqual(
            self.converges(), [CATALOG_CHANGED | 1 | 512]
        )  # the fixture never converged: no fingerprint (1) or workspace-state (512)
        self.assertEqual(content(self.root), self.official)
        self.assertEqual(self.saved(), official)
        self.assertEqual((self.root / XD.SET / 'content.sha256').read_bytes(), self.official_text.encode())
        self.assertEqual(self.state(), 'official')
        self.plain_writes_nothing()
        self.menu_again()
        (self.root / 'content/op1_factory.json').write_bytes(b'{"catalog": "another tool"}\n')
        lines = []
        self.assertEqual(dev_persist.run(self.dev, self.image, XD.BUILD, XD.OPEN_XY, lines.append), 0, lines)
        self.wait_os()
        self.assertEqual(self.saved(), official)
        self.menu_again()
        self.switched(self.base, official=True)  # the official content back, byte for byte

    @pytest.mark.gate  # a simulator chain: the menu, a plain power-on, two saves, a save back
    @pytest.mark.uses('sim/')
    def test_another_tools_catalog_is_never_saved_as_official(self):
        """No saved copy and another tool's catalog: the menu saves none, the power-on boots as found, the switch away
        refuses. A damaged copy: the switch away puts Open-XY's additions back (#331) and saves that instead."""
        shutil.rmtree(self.root / SAVED, ignore_errors=True)
        (self.root / 'content/op1_factory.json').write_bytes(b'{"catalog": "another tool"}\n')  # never put back
        self.menu_again()
        self.assertIsNone(self.saved())
        self.plain()
        self.assertEqual(
            self.converges(), [1 | 512]
        )  # no fingerprint (1) or workspace-state (512) yet, the catalog not in doubt
        self.assertEqual(self.live_catalog(), b'{"catalog": "another tool"}\n')
        self.menu_again()
        lines = []
        self.assertNotEqual(dev_persist.run(self.dev, self.image, XD.BUILD, XD.OPEN_XY, lines.append), 0)
        self.assertIn('another tool changed op1_factory.json', '\n'.join(lines))
        self.assertIsNone(self.saved())
        (self.root / SAVED).mkdir(parents=True)
        (self.root / SAVED / 'op1_factory.json').write_bytes(b'{"damaged": true}\n')
        (self.root / SAVED / 'content.sha256').write_bytes(self.official_text.encode())
        (self.root / 'content/op1_factory.json').write_bytes(open_xy())
        self.menu_again()
        self.assertEqual(dev_persist.run(self.dev, self.image, XD.BUILD, XD.OPEN_XY, lines.append), 0, lines)
        self.wait_os()
        self.assertEqual(self.saved(), (CATALOG, self.official_text.encode()))
        self.menu_again()
        self.switched(self.base, official=True)


if __name__ == '__main__':
    unittest.main()
