"""In the simulator: the device settings over USB (settings.get, settings.set: protocol 1.43), through xyf
settings (xyf.py, clients/python/src/xy_forever/device_settings.py). A change takes the Settings pages' own path: in effect at once
(USB mode MTP turns serial off for the next request), saved to settings.json a quiet moment after the last change,
Ask before control included (a host may change it too); a settings.json from a newer XY Forever is refused with the pages'
reason and kept. The firmware labels match the spec's: tests/test_settings.py. Needs clang++ and the private stock
1.2.1 images (skipped without them). No device access."""

import argparse
import json
import struct
import unittest

import pytest
import test_simulator as T

from xy_forever import device_settings as ds
from xy_forever import host_trust, menu_log, xyf
from xy_forever import usb_proto as P

NEWER = b'{"schema":"xy-forever.settings","schema_version":2,"power_on":"always"}\n'


@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class SettingsOverUsb(T.Driver, unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    tearDown, connect, wait = T.SimulatorTest.tearDown, T.SimulatorTest.connect, T.SimulatorTest.wait

    def setUp(self):
        if (
            'repair' in self._testMethodName
        ):  # a start that repairs storage (a slow checkpoint), Ask before USB control as stored
            T.SimulatorTest.setUp(self, ask=True, faults={'needs_repair': 1, 'unmount_ms': 600000})
            return
        # a newer XY Forever's record, before the menu reads it
        T.SimulatorTest.setUp(self, settings=NEWER if 'newer' in self._testMethodName else None)

    def stored(self):
        return json.loads((self.dir / 'yaffs2/xy-forever/settings.json').read_text())

    def saved(self, dev):
        """settings.get once the latest change is written (the device's quiet moment passed on its clock)."""

        def written():
            code, f = ds.read(dev)
            self.assertEqual(code, 0)
            return not f['saving'] and f

        return self.until(written, 'the save', 50)

    def xyf(self, *change, yes=False):
        """xyf settings on a connection of its own (the simulator serves one: an earlier one ends): (exit code, its
        lines)."""
        said = []
        args = argparse.Namespace(change=list(change), yes=yes, wait=5.0, verbose=False)
        code = xyf.settings(
            args, said.append, connect=lambda timeout, log=None, waiting=None: (self.connect(), 'sim', '')
        )
        return code, said

    @pytest.mark.sim
    def test_a_change_applies_at_once_and_is_saved_like_a_knob(self):
        """Kept: the whole path of a change from a host: read, set (confirm too), saved after the quiet moment,
        refusals, and MTP only cutting serial off for the next request."""
        code, said = self.xyf()
        self.assertEqual(code, 0, said)
        self.assertTrue(said[0].startswith('menu at power-on   play held'), said)  # the seed: the defaults, confirm off
        self.assertIn('ask before control off', said[2])
        dev = self.connect()
        self.assertEqual(ds.change(dev, 'saver', 'off'), 4)
        self.assertEqual(ds.change(dev, 'ask before control', 'on'), 1)  # a host may change it too
        code, f = ds.read(dev)
        self.assertEqual((code, f['saver'], f['confirm'], f['saving']), (0, 4, 1, 1))  # in effect, not written yet
        self.assertEqual(self.saved(dev)['newer'], 0)
        self.assertEqual((self.stored()['saver'], self.stored()['confirm']), ('off', True))
        code, said = self.xyf('set', 'power_on', 'always')
        self.assertEqual(
            (code, said), (0, ['xyf settings: menu at power-on is now always: ' + ds.SETTINGS[0]['values'][1]['doc']])
        )
        dev = self.connect()
        self.assertEqual(self.saved(dev)['power_on'], 1)
        self.assertEqual(self.stored()['power_on'], 'always')
        self.assertEqual(ds.change(dev, 'workspaces', 'off'), 0)  # the workspace swapping setting, as the others
        self.assertEqual(self.saved(dev)['workspaces'], 0)
        self.assertIs(self.stored()['workspaces'], False)
        for bad in (struct.pack('<III', 1, 5, 0), struct.pack('<III', 1, 4, 2), b''):  # no such setting or value
            self.assertEqual(dev.call(P.ids.SETTINGS_SET, bad)[0], P.ids.S_BAD_REQUEST)
        self.assertEqual(self.xyf('set', 'usb', 'mtp_only')[0], 2)  # serial off needs --yes, refused before connecting
        self.assertEqual(ds.read(dev)[1]['usb'], 0)
        code, said = self.xyf('set', 'usb', 'mtp_only', yes=True)
        self.assertEqual((code, said[-1]), (0, 'xyf settings: ' + ds.SERIAL_OFF_WARNING))
        dev = self.connect()
        with self.assertRaises(host_trust.SerialOff):  # the next request: serial_off, nothing done
            ds.read(dev)
        self.assertIn('serial=off', dev.hello()[1])
        dev.t.close()
        self.assertEqual(self.xyf(), (2, ['xyf settings: ' + host_trust.SERIAL_OFF]))  # one line on how to get it back
        self.assertEqual(
            len([line for line in (self.dir / 'log.txt').read_text().splitlines() if 'settings: usb set row' in line]),
            5,
        )

    @pytest.mark.sim
    def test_numeric_words_set_the_value_they_name(self):
        """The screen saver's words are numbers (1, 2, 5, 10): xyf settings set saver 2 sets 2 min, not 1 min (the value
        number was sent as text and read as the word "1"); every value reads back as set, by the command and by ds.change."""
        saver = ds.setting('saver')
        for i, v in enumerate(saver['values']):
            code, said = self.xyf('set', 'saver', v['word'])
            self.assertEqual(code, 0, said)
            self.assertTrue(said[0].startswith('xyf settings: screen saver is now %s' % v['label']), said)
            dev = self.connect()
            self.assertEqual(ds.read(dev)[1]['saver'], i, v)
            self.assertEqual(ds.change(dev, 'saver', v['word']), i)
            self.assertEqual(ds.read(dev)[1]['saver'], i, v)

    @pytest.mark.sim
    def test_a_change_is_saved_before_a_boot_over_usb(self):
        """A change still waiting for its quiet moment is saved before a boot that USB starts (menu.continue), as
        before PLAY's: settings.json has it once the OS runs."""
        dev = self.connect(startup_ready=True)
        self.assertEqual(ds.change(dev, 'saver', '10'), 3)
        self.assertEqual(ds.read(dev)[1]['saving'], 1)  # not written yet
        self.assertEqual(dev.call(P.ids.CONTINUE, b'')[0], P.ids.S_OK)
        self.wait(lambda status: status['a'] == status['b'] == 'os', 'the OS')
        self.assertEqual(self.stored().get('saver'), '10')

    @pytest.mark.sim
    def test_a_change_survives_a_restart_asked_for_at_once(self):
        """A change still waiting for its quiet moment is saved before device.reboot and before a dry run, also when an
        upload was cut short. Before, the restart lost a change the tool had said was made."""
        staging = P.ids.PUT_BEGIN, struct.pack('<II', 4096, 0) + bytes(32)
        streamed = P.ids.WRITE_BEGIN, b'/yaffs2/cut.bin\0' + struct.pack('<II', 4096, 0) + bytes(32)
        for word, kind, payload, upload in (
            ('10', P.ids.REBOOT, 1, staging),
            ('5', P.ids.REBOOT, 2, streamed),
            ('2', P.ids.CONTINUE, 1, None),
        ):
            with self.subTest(word):
                dev = self.connect(startup_ready=True)
                if upload:
                    self.assertEqual(dev.call(*upload)[0], P.ids.S_OK)
                ds.change(dev, 'saver', word)
                self.assertEqual(ds.read(dev)[1]['saving'], 1)  # not written yet
                boots = self.sim.status()['b_boots']
                self.assertEqual(dev.call(kind, struct.pack('<I', payload))[0], P.ids.S_OK)
                self.wait(lambda s, boots=boots: s['b_boots'] > boots, 'the restart')
                self.assertEqual(self.stored().get('saver'), word)
                if kind == P.ids.REBOOT and payload == 1:
                    self.wait(lambda s: s['a'] == s['b'] == 'os', 'the OS')
                    self.sim.control('power play')
                self.wait(lambda s: s['listening'], 'the menu')

    @pytest.mark.sim
    def test_a_save_that_fails_is_written_again_then_reported_failed(self):
        """Kept: a change whose write fails (no room left on A: space 0) is written again at the next quiet moment, so
        one that failed once is saved, never reported failed; one whose writes keep failing stops after three, reported
        failed (saving 2: never "saved"), and the next change writes it. Before, a failed write was written again only
        by the next change or by leaving the Settings pages."""
        dev = self.connect()

        def failed():  # the settings.json writes that failed
            lines = menu_log.live(dev)[3]
            jobs = {x.split(' | ')[1] for x in lines if 'record write | /yaffs2/xy-forever/settings.json' in x}
            return sum(1 for x in lines if ' | FAILED' in x and x.split(' | ')[1] in jobs)

        until = lambda done: self.until(done, 'the write', 50)
        self.sim.set('space', 0)
        self.assertEqual(ds.change(dev, 'saver', '10'), 3)
        until(lambda: failed() == 1)
        self.assertEqual(ds.read(dev)[1]['saving'], 1)  # written again at the next quiet moment
        self.sim.set('space', -1)
        self.assertEqual(self.saved(dev)['saver'], 3)
        self.assertEqual(self.stored()['saver'], '10')
        self.sim.set('space', 0)
        self.assertEqual(ds.change(dev, 'saver', 'off'), 4)
        until(lambda: failed() == 4)  # three writes of this change
        until(lambda: ds.read(dev)[1]['saving'] == 2)
        self.sim.advance(5000)  # no more writes
        self.assertEqual((failed(), ds.read(dev)[1]['saving'], self.stored()['saver']), (4, 2, '10'))
        self.sim.set('space', -1)
        self.assertEqual(ds.change(dev, 'saver', 'off'), 4)  # the next change writes it
        self.assertEqual(self.saved(dev)['saver'], 4)
        self.assertEqual(self.stored()['saver'], 'off')

    @pytest.mark.sim
    def test_a_newer_record_is_refused_and_kept(self):
        """Kept: a newer XY Forever's settings.json reads as the defaults with newer set; a change is refused with the
        pages' reason and the file stays as it was."""
        dev = self.connect()
        code, f = ds.read(dev)
        self.assertEqual((code, f['newer'], f['power_on']), (0, 1, 0))
        with self.assertRaisesRegex(ds.Refused, 'The settings are from a newer XY Forever'):
            ds.change(dev, 'saver', '5')
        dev.t.close()
        code, said = self.xyf()
        self.assertEqual(
            said[-1],
            'settings.json is from a newer XY Forever: these are the defaults (but ask before control is on), and nothing '
            'can be changed.',
        )
        self.sim.advance(2000)
        self.assertEqual((self.dir / 'yaffs2/xy-forever/settings.json').read_bytes(), NEWER)

    @pytest.mark.sim
    def test_ask_before_control_is_off_unless_settings_json_says_otherwise(self):
        """Kept: the default, as an OP-XY updated from an XY Forever that asked by default finds it: no settings.json,
        or one without confirm, asks nothing; true asks, and so does a file that cannot be parsed."""
        head = b'{"schema":"xy-forever.settings","schema_version":1'
        for name, settings, asks in (
            ('no file', False, False),
            ('no confirm', head + b',"saver":"5"}\n', False),
            ('confirm false', head + b',"confirm":false}\n', False),
            ('confirm true', head + b',"confirm":true}\n', True),
            ('broken', head + b',"confirm":fal', True),
            ('empty', b'', True),
        ):
            with self.subTest(name):
                self.tearDown()
                T.SimulatorTest.setUp(self, settings=settings, ask=True)
                dev = self.connect()
                self.assertIn(';confirm=%d;' % asks, dev.hello()[1])
                code, _ = dev.once(P.ids.SETTINGS_GET, struct.pack('<I', 1))
                self.assertEqual(code, P.ids.S_WAITING if asks else P.ids.S_OK)
                self.assertEqual(self.lines('trust: asks'), [''] if asks else [])

    @pytest.mark.sim
    def test_only_a_press_made_after_the_question_was_read_answers_it(self):
        """Kept: m4 meant for the page the question covers never allows the computer, nor m1 refuses it: a press counts
        from 400 ms after the question is on the display, for each question anew."""
        self.tearDown()
        T.SimulatorTest.setUp(
            self, settings=b'{"schema":"xy-forever.settings","schema_version":1,"confirm":true}\n', ask=True
        )
        ask = lambda dev: dev.once(P.ids.JOB_STATUS, struct.pack('<I', 0))[0]

        def press(key):
            pressed = len(self.lines('menu: real key'))
            for down in 1, 0:
                self.assertTrue(self.sim.control(f'realkey {key} {down}').get('ok'))
            self.wait(lambda s: len(self.lines('menu: real key')) >= pressed + 2, 'the key')
            self.sim.advance(20)

        for turn, (key, answer) in enumerate(((9, 'allowed'), (6, 'refused')), 1):
            dev = self.connect()
            self.assertEqual(ask(dev), P.ids.S_WAITING)
            press(key)
            self.assertEqual((ask(dev), len(self.lines('trust: asks'))), (P.ids.S_WAITING, turn))
            self.assertEqual(len(self.lines('trust: answer')), turn - 1)
            self.wait(lambda s, n=turn: len(self.lines('trust: its keys count')) == n, 'the question read')
            self.assertEqual(ask(dev), P.ids.S_WAITING)
            press(key)
            self.wait(lambda s, n=turn: len(self.lines('trust: answer')) == n, 'the answer')
            self.assertEqual(self.lines('trust: answer')[-1].strip(), answer)
            dev.t.close()
            self.sim.control('unplug')

    @pytest.mark.sim
    def test_usb_is_refused_until_the_settings_are_read_after_a_storage_repair(self):
        """Kept: while a start repairs storage, settings.json is not read yet: every request but hello is refused
        as not ready, with no "Let this computer control your OP-XY?" (the seed's Ask before control is off); once the repair ends and
        the settings are read, the same request is answered, still without a question."""
        dev = self.connect()  # hello: answered during the repair
        self.wait(lambda s: s['rw_open'] == 1, what='the repair mounted read-write')
        code, _ = dev.once(P.ids.JOB_STATUS, struct.pack('<I', 0))
        self.assertEqual((code, self.lines('trust: asks')), (P.ids.S_NOT_READY, []))
        self.assertIn(';trust=none', dev.hello()[1])
        self.sim.set('unmount_ms', 0)  # the checkpoint ends: the repair is done, A serves, B reads its settings
        for _ in range(200):
            code, _ = dev.once(P.ids.JOB_STATUS, struct.pack('<I', 0))
            if code != P.ids.S_NOT_READY:
                break
            self.sim.advance(50)
        # Answered: the start's first job, or none yet when the host comes before it starts.
        self.assertIn(code, (P.ids.S_OK, P.ids.S_NOT_FOUND))
        self.assertEqual(self.lines('trust: asks'), [])


if __name__ == '__main__':
    unittest.main()
