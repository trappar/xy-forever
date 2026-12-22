"""In the simulator: the menu saves its log while a boot plan's step links files to blobs. A refuses a link while B holds
a file open, so the log's file must be closed before a job asks for one. The simulator keeps that file open over many
menu passes, as slow storage does: a pack taken over, a firmware's content installed, the first start's
stock recovery copy.
Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import struct
import time
import unittest

import pytest
import test_sim_adopt
import test_sim_content_switch
import test_sim_pack_take_over
from sim_base import STOP, UNAVAILABLE
from test_sim_pack_import import PackSetup

from xy_forever import bounds, device_jobs
from xy_forever.usb_proto import ids

PASSES = 60


class Case:
    held = PackSetup.held

    def writes(self):
        return self.sim.log.read_text(errors='replace').count('menu log: written in plan step')

    def writing(self):
        """The plan runs, the clock held, in its first step's log write."""
        self.sim.set('hold_clock', 1)
        while (code := self.held(lambda: device_jobs.converge(self.dev, 1)[0])) == ids.S_BUSY:
            self.sim.advance(10)
        self.assertEqual(code, ids.S_OK)
        self.sim.until(self.writes, 'the write')

    def log_saved(self):
        """The log was written during the plan: its write met the job's."""
        self.assertIn('menu log: written in plan step 1 ', self.sim.log.read_text(errors='replace'))


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class APackTakenOver(Case, test_sim_pack_take_over.PackTakeOver):
    def test_every_file_is_linked(self):
        self.save('disable', 'theirs', (None, None))
        self.sim.set('log_open_passes', PASSES)
        self.sim.set('a_slow_ms', 2)  # the log's write begins before the first link
        labels = [label for _, _, label in self.boot()]
        self.assertEqual(labels, ['Taking over Theirs', 'Turning off Theirs', 'Saving settings'])
        self.taken_over(self.root / 'xy-forever/packs/theirs')
        self.log_saved()

    def test_a_request_past_the_keepalive_does_not_end_the_write(self):
        """A keepalive goes out 250 ms after the link's last message: the write waits for its answer and goes on."""
        self.save('disable', 'theirs', (None, None))
        self.sim.set('a_slow_ms', 260)
        self.writing()
        log = self.root / 'xy-forever/log/menu.txt'
        self.sim.until(lambda: log.exists() and 'plan: step | 1/3' in log.read_text(), 'the log written', 20000)
        self.assertEqual(self.writes(), 1)

    def test_stop_ends_the_write(self):
        """STOP with the log's file open: the plan ends, and the log is written after it."""
        self.save('disable', 'theirs', (None, None))
        self.sim.set('a_slow_ms', 2)  # the log's write begins before the first link
        self.sim.set('log_open_passes', 1 << 30)  # it never closes by itself
        self.writing()
        for pressed in (1, 0):
            self.held(lambda pressed=pressed: self.dev.call(ids.KEY, struct.pack('<II', STOP, pressed)))
        log = self.root / 'xy-forever/log/menu.txt'
        self.sim.until(lambda: log.exists() and 'Stopped' in log.read_text(), 'the plan stopped and logged')


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class AFirmwaresContentInstalled(Case, test_sim_content_switch.SyntheticSwitch):
    def test_every_file_is_linked(self):
        entry = self.build('alpha')
        self.assertEqual(self.dev.set_startup(entry), ids.S_OK)
        self.sim.set('log_open_passes', PASSES)
        deadline = time.monotonic() + bounds.WAIT_S
        while (code := device_jobs.converge(self.dev, 1)[0]) == ids.S_BUSY:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)
        self.sim.until(lambda: self.sim.status()['b'] == 'os', 'the OS', 5000)
        self.assertEqual(test_sim_content_switch.content(self.root), self.expected(entry))
        self.log_saved()

    def test_a_lost_link_ends_the_write_and_the_job(self):
        """A goes silent with the log's file open: the job doesn't wait for that write, it ends as failed."""
        self.assertEqual(self.dev.set_startup(self.build('alpha')), ids.S_OK)
        self.sim.set('log_open_passes', 1 << 30)  # it never closes by itself
        self.writing()
        self.sim.set('a_silent', 1)
        self.sim.until(lambda: '] menu: save failed: ' in self.sim.log.read_text(errors='replace'), 'the job ended')


@pytest.mark.gate  # a whole first start
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class TheFirstStartsRecoveryCopy(Case, test_sim_adopt.Onboarding):
    def test_every_file_is_linked(self):
        self.start(play=False, seed=test_sim_adopt.seeder({}), faults={'log_open_passes': PASSES})
        self.connect()
        self.set_up()
        recovery = self.root / 'xy-forever/recovery'  # a copy that failed leaves "checked", and is not tried again
        self.assertEqual((recovery / 'content.sha256').read_bytes(), test_sim_adopt.official_list())
        self.log_saved()


for case in (
    APackTakenOver,
    AFirmwaresContentInstalled,
    TheFirstStartsRecoveryCopy,
):  # the bases' own tests: in their files
    for name in dir(case):
        if name.startswith('test_') and name not in vars(case):
            setattr(case, name, None)
del case
