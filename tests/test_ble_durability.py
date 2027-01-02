"""Card loss and protected authorization at exact boundaries on both simulated processors."""

import hashlib
import os
import struct
import unittest

import pytest
import test_ble_update as ble
import test_simulator as simtests

from xy_forever import usb_proto as P
from xyf_dev import sim


@pytest.mark.gate
@unittest.skipIf(simtests.UNAVAILABLE, simtests.UNAVAILABLE)
class Card(ble.Board, unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.files = self.dir / 'yaffs2/xy-forever'
        self.job = self.files / 'bluetooth.job'
        self.card = self.dir / 'bootpart.bin.ble-card'
        self.scratch = self.files / 'tmp/put-0003bc90-454c4258'

    def restart(self):
        self.sim.stop()
        self.sim = sim.Simulator(
            self.dir / 'yaffs2',
            self.dir / 'bootpart.bin',
            binary=self.out,
            log=self.dir / 'restart.log',
            ble_harness=True,
        ).start()
        self.sim.advance(15000)
        return self.sim.control('ble status')

    def idle(self, result):
        self.assertNotIn(result['result'], (0, 2))
        self.assertEqual((result['prepares'], result['chunks']), (0, 0))
        state = self.sim.status()
        self.assertTrue(state['listening'])
        self.assertEqual((state['boot_writes'], state['rw_open']), (0, 0))

    def test_flush_timeout_latches_until_power_and_keeps_status(self):
        self.sim.set('ble_flush_fault', 2)
        result = self.command('ble adapter')
        self.idle(result)
        self.assertTrue(result['uncertain'])
        self.assertTrue(self.scratch.exists())  # visible, still in the card cache
        before = self.sim.status()
        self.sim.set('ble_flush_fault', 0)
        dev = self.connect()
        self.assertEqual(dev.call(P.STATUS)[0], 0)
        for cmd in (
            P.CONTINUE,
            P.ids.LIBRARY_BOOT,
            P.ids.MENU_CONVERGE,
            P.ids.UNINSTALL_START,
            P.ids.INSTALL,
            P.ids.UNINSTALL,
            P.ids.STORAGE_SPACE,
            P.ids.READ_FILE,
            P.ids.WRITE_BEGIN,
            P.ids.PUT_BEGIN,
        ):
            self.assertEqual(dev.call(cmd)[0], P.ids.S_REFUSED, cmd)
        for target in range(3):
            self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', target))[0], P.ids.S_REFUSED)
        self.idle(self.button_4())
        after = self.sim.status()
        for key in ('a_boots', 'b_boots', 'storage_ops', 'rw_mounts', 'stage2_opens', 'boot_writes'):
            self.assertEqual(after[key], before[key], key)
        dev.t.close()
        self.idle(self.command('power plain'))
        self.assertFalse(self.scratch.exists())
        self.assertFalse(self.journal.exists())
        self.assertEqual(self.button_4()['result'], 2)  # only after a cold start and owner action

    def test_an_unflushed_rename_can_disappear_on_actual_process_loss(self):
        self.sim.set('ble_store_hold', 105)
        self.assertEqual(self.command('ble adapter')['held'], -105)
        self.assertEqual(self.job.read_bytes()[5:7], bytes((1, 1)))  # visible before flush 2
        self.assertFalse(self.journal.exists())
        self.idle(self.restart())
        self.assertFalse(self.job.exists())
        self.assertFalse(self.journal.exists())
        self.assertEqual(self.chip.read_bytes()[8], 1)
        self.assertEqual(self.button_4()['result'], 2)

    def test_first_grant_survives_process_loss_but_public_data_alone_cannot_grant(self):
        self.sim.set('ble_store_hold', 108)
        self.assertEqual(self.command('ble adapter')['held'], -108)
        self.assertEqual(self.journal.read_bytes(), self.job.read_bytes()[:64])
        result = self.restart()
        self.assertEqual((result['result'], result['prepares']), (2, 1))
        self.assertEqual(self.job.read_bytes()[5:7], bytes((3, 2)))
        self.assertEqual(self.command('power plain')['result'], 0)
        self.assertEqual(self.sim.status()['b'], 'os')

    def test_same_rename_with_torn_durable_bytes_does_not_activate(self):
        self.sim.set('ble_loss', 2)
        self.sim.set('ble_store_hold', 105)
        self.assertEqual(self.command('ble adapter')['held'], -105)
        visible = self.job.read_bytes()
        self.idle(self.restart())
        self.assertNotEqual(self.job.read_bytes(), visible)
        self.assertFalse(self.journal.exists())

    def test_receipt_gap_uses_the_previous_grant_after_a_real_process_restart(self):
        self.sim.set('ble_store_hold', 307)
        self.assertEqual(self.command('ble adapter')['held'], -307)
        self.assertEqual(self.job.read_bytes()[5], 3)
        self.assertEqual(self.journal.read_bytes()[5], 1)
        result = self.restart()
        self.assertEqual((result['result'], result['prepares'], result['chunks']), (2, 0, 0))
        self.assertEqual(self.job.read_bytes(), self.journal.read_bytes())
        self.assertEqual(self.job.read_bytes()[5:7], bytes((3, 1)))

    def test_failed_second_try_publication_restores_only_the_previously_authorized_pair(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble adapter')['result'], 8)
        self.sim.set('ble_store_cut', 107)
        result = self.command('power play')
        self.assertEqual(self.sim.status()['cuts'], 1)
        self.assertEqual((result['result'], result['prepares']), (8, 1))
        self.assertEqual(self.job.read_bytes()[5:7], bytes((1, 2)))
        self.assertEqual(self.journal.read_bytes(), self.job.read_bytes()[:64])
        self.assertEqual(self.command('power play')['result'], 8)
        self.assertEqual(self.journal.read_bytes()[6], 3)
        self.sim.set('ble_fault', 0)
        self.assertEqual(self.command('power plain')['result'], 5)
        self.assertEqual(self.button_4()['result'], 2)

    def test_newer_authority_blocks_a_rollback_even_if_the_old_job_is_pinned(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble adapter')['result'], 8)
        old = self.job.read_bytes()
        self.sim.set('ble_loss', 3)
        self.sim.set('ble_store_cut', 108)
        self.idle(self.command('power play'))
        self.assertEqual(self.job.read_bytes(), old)
        self.assertEqual(self.journal.read_bytes()[6], 2)
        self.journal.write_bytes(old[:64])  # replay both legacy files against the independent head
        self.idle(self.restart())

    def test_false_positive_card_readback_is_no_proof_of_future_durability(self):
        # Negative control. Both reads succeeded, so the chip has already erased and accepted data.
        self.sim.set('ble_fault', 8)
        result = self.command('ble adapter')
        self.assertEqual((result['result'], result['prepares'], result['chunks']), (8, 1, 494))
        self.assertEqual(self.job.read_bytes()[:64], self.journal.read_bytes())
        self.sim.stop()
        self.job.unlink()  # a card that lied about persistence
        self.idle(self.restart())
        self.assertFalse(self.job.exists())
        self.assertEqual(self.button_4()['result'], 2)

    def test_missing_virtual_chip_does_not_synthesize_an_original_after_an_erase(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble adapter')['result'], 8)
        self.sim.stop()
        self.chip.unlink()
        pending = self.journal.read_bytes()
        self.idle(self.restart())
        self.idle(self.button_4())
        self.assertFalse(self.chip.exists())
        self.assertEqual(self.journal.read_bytes(), pending)

    def test_a_zero_length_torn_job_can_be_repaired_but_only_when_asked(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble adapter')['result'], 8)
        self.sim.stop()
        self.job.write_bytes(b'')
        self.idle(self.restart())
        self.assertEqual(self.job.read_bytes(), b'')
        self.assertEqual(self.button_4()['result'], 2)

    def test_interrupted_snapshot_never_overwrites_a_later_external_edit(self):
        self.sim.set('ble_store_hold', 105)
        self.assertEqual(self.command('ble adapter')['held'], -105)
        self.sim.stop()
        self.job.write_bytes(b'newer owner file')
        self.idle(self.restart())
        self.assertEqual(self.job.read_bytes(), b'newer owner file')
        self.idle(self.command('power play'))
        self.assertEqual(self.job.read_bytes(), b'newer owner file')

    def test_neither_hard_nor_symbolic_alias_is_written(self):
        mine = self.files / 'mine'
        mine.write_bytes(b'unchanged')
        self.scratch.parent.mkdir(exist_ok=True)
        for name in (self.scratch, self.job):
            for make in (os.link, os.symlink):
                with self.subTest(name=name.name, make=make.__name__):
                    make(mine, name)
                    self.idle(self.command('ble adapter'))
                    self.assertEqual(mine.read_bytes(), b'unchanged')
                    self.assertTrue(name.exists())
                    name.unlink()
                    self.command('power play')  # each storage fault ends the current card session
        self.assertFalse(self.journal.exists())

    def test_committed_grant_survives_an_unrelated_temporary_after_rename(self):
        self.sim.set('ble_store_hold', 108)
        self.assertEqual(self.command('ble adapter')['held'], -108)
        self.sim.stop()
        ticket = self.journal.read_bytes()
        self.scratch.write_bytes(b'')
        self.idle(self.restart())
        self.assertEqual(self.scratch.read_bytes(), b'')
        self.assertEqual(self.card.read_bytes()[16:48], hashlib.sha256(ticket).digest())
        self.assertEqual(self.journal.read_bytes(), ticket)
        self.assertTrue(self.sim.control('ble status')['uncertain'])

    def test_short_prefix_does_not_prove_scratch_ownership(self):
        self.sim.set('ble_store_hold', 103)
        self.assertEqual(self.command('ble adapter')['held'], -103)
        self.sim.stop()
        short = self.scratch.read_bytes()[:16]
        self.scratch.write_bytes(short)
        self.idle(self.restart())
        self.assertEqual(self.scratch.read_bytes(), short)

    def test_a_shortened_flushed_temporary_is_not_ours_to_delete(self):
        self.sim.set('ble_store_hold', 104)
        self.assertEqual(self.command('ble adapter')['held'], -104)
        self.sim.stop()
        short = self.scratch.read_bytes()[:64]
        self.scratch.write_bytes(short)
        self.idle(self.restart())
        self.assertEqual(self.scratch.read_bytes(), short)

    def test_malformed_intent_never_directs_a_rollback_even_with_a_matching_checksum(self):
        self.sim.set('ble_store_hold', 105)
        self.assertEqual(self.command('ble adapter')['held'], -105)
        self.sim.stop()
        visible = self.job.read_bytes()
        raw = bytearray(self.card.read_bytes()[:-32])
        raw[80] ^= 1  # first intended record, no prior job
        self.card.write_bytes(raw + hashlib.sha256(raw).digest())
        self.idle(self.restart())
        self.assertEqual(self.job.read_bytes(), visible)

    def test_torn_temporary_is_not_torn_again_during_recovery(self):
        self.sim.set('ble_loss', 2)
        self.sim.set('ble_store_hold', 103)
        self.assertEqual(self.command('ble adapter')['held'], -103)
        original = self.scratch.read_bytes()
        self.idle(self.restart())
        damaged = self.scratch.read_bytes()
        self.assertEqual(damaged, original[: len(original) // 2])
        self.idle(self.restart())
        self.assertEqual(self.scratch.read_bytes(), damaged)

    def test_empty_owner_job_and_absent_previous_job_are_distinct(self):
        self.sim.set('ble_store_hold', 104)
        self.assertEqual(self.command('ble adapter')['held'], -104)
        self.sim.stop()
        scratch = self.scratch.read_bytes()
        self.job.write_bytes(b'')
        self.idle(self.restart())
        self.assertEqual(self.job.read_bytes(), b'')
        self.assertEqual(self.scratch.read_bytes(), scratch)

    def test_a_copied_harness_and_chip_cannot_opt_in_a_new_process(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble adapter')['result'], 8)
        self.sim.stop()
        before = self.chip.read_bytes()
        for keep_card in (True, False):
            if not keep_card:
                self.card.unlink()
            with sim.Simulator(
                self.dir / 'yaffs2', self.dir / 'bootpart.bin', log=self.dir / 'default.log', play=False
            ) as sim_owner:
                sim_owner.advance(10000)
                result = sim_owner.control('ble status')
                self.assertNotIn(result['result'], (0, 2))
                self.assertEqual((result['prepares'], result['chunks'], result['exits']), (0, 0, 0))
                self.assertFalse(sim_owner.control('ble adapter')['ok'])
                self.assertEqual(before, self.chip.read_bytes())
