"""In the simulator: converging at power-on (#197, step B), when another tool wrote /yaffs2/content/op1_factory.json
(#507): a plain power-on puts the default's own catalog back, and that catalog is never saved as official. xyf dev's
fixture (test_sim_xyf_dev). Needs clang++ and the private stock 1.2.1 images (skipped without them). No device
access."""

import shutil
import unittest

import pytest
import test_sim_xyf_dev as XD
from sim_base import CATALOG, UNAVAILABLE
from test_sim_content_set import open_xy
from test_sim_content_switch import Switch, content

from xy_forever import dev_persist

CONVERGE = 'menu: power-on converge: doubt '  # host/sim/devices.cpp, as key_ui.cpp
CATALOG_CHANGED = 256  # #507: converge.hpp doubt_catalog
SAVED = 'xy-forever/content-official'


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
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
    @pytest.mark.uses('host/sim/')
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
    @pytest.mark.uses('host/sim/')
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
    @pytest.mark.uses('host/sim/')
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
