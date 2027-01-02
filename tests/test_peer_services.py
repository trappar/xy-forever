"""Check necessary cold SPI lifecycle predicates; fixtures are not live state."""

import copy
import random
import struct
import unittest

import xyf_hosttest

(
    OK,
    WAITING,
    CHOOSE,
    ADMIT,
    READY,
    UNAVAILABLE,
    IDENTITY,
    ROLE,
    LIFECYCLE,
    IRQ,
    BOUNDS,
    PROTOCOL,
    TIMEOUT,
    DRAIN,
    CLOSE,
) = range(15)
INTERRUPT = ('id', 'index', 'handler', 'context', 'control')
BEFORE = (
    'role',
    'gpio_role',
    'driver',
    'vtable',
    'spi',
    'tx_dma',
    'rx_dma',
    'interrupt_mask',
    'spi_control',
    'spi_status',
    'spi_count',
    'tx_config',
    'rx_config',
    'driver_phase',
    'active_request',
    'queue_head',
    'queue_tail',
    'deferred_head',
    'deferred_tail',
    'gpio_table',
    'gpio_slots',
)
AFTER = ('tx_pending', 'rx_pending', 'direction', 'primary_state', 'pending_request', 'released', 'protocol_state')


class Interrupt:
    def __init__(self, *values):
        for name, value in zip(INTERRUPT, values or (0,) * 5):
            setattr(self, name, value)


class Snapshot:
    """target/link/peer_services.hpp's Snapshot: its words in order (pack: the bytes the check reads)."""

    def __init__(self):
        for name in BEFORE + AFTER:
            setattr(self, name, 0)
        self.gpio_matches = [0, 0]
        self.interrupts = [Interrupt() for _ in range(6)]

    def pack(self):
        words = [getattr(self, n) for n in BEFORE] + self.gpio_matches + [getattr(self, n) for n in AFTER]
        for i in self.interrupts:
            words += [getattr(i, n) for n in INTERRUPT]
        return struct.pack('<%dI' % len(words), *words)


def configured(role, opened=False):
    s = Snapshot()
    s.role = s.gpio_role = role
    s.driver = 0x88080000
    s.interrupt_mask = 1 << 11
    s.vtable = 0x11906F24 if role else 0x119072F0
    s.spi = 0x20055004 if role else 0x20057004
    s.tx_dma = 0x20080000 if role else 0x20084000
    s.rx_dma = s.tx_dma + 0x1000
    s.primary_state = 0 if role else 0x88090000
    s.gpio_table = 0x11B00000
    s.gpio_slots = 6
    s.gpio_matches[0] = s.gpio_matches[1] = 1  # the vector observed on the device
    ids = (0x26, 0x24, 0x25, 0x27) if role else (0x2E, 0x2C, 0x2D, 0x2F)
    handlers = (
        (0x889F4F5E, 0x889F4FA2, 0x889F585C, 0x11A00200) if role else (0x889F4F5E, 0x889F4FA2, 0x889F5DC6, 0x889F64D0)
    )
    for i in range(4):
        s.interrupts[i].id = ids[i]
        if opened:
            s.interrupts[i] = Interrupt(ids[i], i + 1, handlers[i], s.driver, 5)
    for i in range(4, 6):
        s.interrupts[i] = Interrupt(0x10 + i, i + 1, 0x88A303D4, 0x88A306E8 + (i - 4) * 0x34, 5)
    if not role:
        s.interrupts[5] = Interrupt(0x15, 0, 0, 0, 0)
    if opened:
        s.spi_control = 0x2000 | (2 if role else 0)
    return s


class PeerServicesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = xyf_hosttest.module('peer_services')
        assert len(Snapshot().pack()) == cls.lib.snapshot_bytes()

    def check(self, s, which=0):
        return self.lib.check(which, s.pack())

    def test_dma_ranges_reject_live_heap_module_stack_and_boot_zero(self):
        valid = ((0x8AA65C00, 32), (0x8AB8C000, 65536), (0x8AD90000, 32), (0x8FFFFFE0, 32))
        for address, count in valid:
            self.assertTrue(self.lib.dma_range(address, count), (hex(address), count))
        invalid = (
            (0x8A000000, 32),
            (0x8A7FFFE0, 64),
            (0x8A800000, 1),
            (0x8A80C000, 32),
            (0x8A80FFE0, 64),
            (0x8AA65BE0, 32),
            (0x8AAFFFE0, 64),
            (0x8AB00000, 32),
            (0x8AB88000, 32),
            (0x8AB8BFE0, 64),
            (0x8AD7FFE0, 64),
            (0x8AD80000, 32),
            (0x8AD8FFE0, 32),
        )
        for address, count in invalid:
            self.assertFalse(self.lib.dma_range(address, count), (hex(address), count))
        # Exact half-open edges: heap end is unaligned, next aligned address is
        # admitted; relocated module start rejects only when actually touched.
        self.assertTrue(self.lib.dma_range(0x8AA65C00, 0x8AB00000 - 0x8AA65C00))
        self.assertFalse(self.lib.dma_range(0x8AA65C00, 0x8AB00001 - 0x8AA65C00))

    def test_dma_ranges_reject_alignment_zero_overflow_and_ram_boundaries(self):
        for address, count in (
            (0, 32),
            (0x89FFFFE0, 32),
            (0x8AB8C001, 32),
            (0x8AB8C000, 0),
            (0x8FFFFFE0, 33),
            (0x90000000, 1),
            (0xFFFFFFE0, 64),
            (0x8AB8C000, 0xFFFFFFFF),
            (0xFFFFFFFF, 1),
        ):
            self.assertFalse(self.lib.dma_range(address, count), (hex(address), count))
        for misalignment in range(1, 32):
            self.assertFalse(self.lib.dma_range(0x8AB8C000 + misalignment, 1))

    def test_request_pool_exact_slots_match_original_valid_driver_predicate(self):
        rng = random.Random(0x706)
        for driver in (0x80000000, 0x88080000, 0x8FFFFE34):
            for offset in range(-16, 0x1DD):
                request = driver + offset
                original = (
                    request >= driver + 0x3C and request < driver + 0x1BC and (request - driver - 0x3C) % 0x60 == 0
                )
                self.assertEqual(bool(self.lib.request_slot(driver, request)), original, (hex(driver), offset))
        for _ in range(500):
            driver = rng.randrange(0x80000000, 0x8FFFFE35, 4)
            slot = rng.choice((0x3C, 0x9C, 0xFC, 0x15C))
            self.assertTrue(self.lib.request_slot(driver, driver + slot))
            self.assertFalse(self.lib.request_slot(driver, driver + slot + 1))
        for driver in (0, 0x7FFFFFFC, 0x8FFFFE38, 0x90000000, 0xFFFFFFFC):
            self.assertFalse(self.lib.request_slot(driver, (driver + 0x3C) & 0xFFFFFFFF))

    def test_both_roles_have_distinct_controller_dma_irq_identities(self):
        for role in (0, 1):
            self.assertEqual(self.check(configured(role)), OK)
            self.assertEqual(self.check(configured(role, True), 1), OK)
            s = configured(role)
            s.spi = 0x20057004 if role else 0x20055004
            self.assertEqual(self.check(s), LIFECYCLE)

    def test_retained_role_checked_strap_only_recorded(self):
        # Seen on the device: PA2 input buffer is disabled at cold time, so the strap reads 0 on both roles.
        for role in (0, 1):
            s = configured(role)
            s.gpio_role = 0
            self.assertEqual(self.check(s), OK)
        s = configured(0)
        s.role = 2
        self.assertEqual(self.check(s), ROLE)

    def test_closed_check_rejects_live_or_deferred_requests(self):
        for name in (
            'spi_control',
            'tx_config',
            'rx_config',
            'active_request',
            'queue_head',
            'queue_tail',
            'deferred_head',
            'deferred_tail',
            'pending_request',
            'tx_pending',
            'rx_pending',
        ):
            s = configured(1)
            setattr(s, name, 1)
            self.assertEqual(self.check(s), LIFECYCLE, name)
        s = configured(1)
        s.interrupts[0].index = 1
        self.assertEqual(self.check(s), IRQ)

    def test_quiet_check_needs_the_hardware_off_not_the_driver_pointers(self):
        # Before b's stock reset. The master close (889f562e) never completes a request it
        # abandons, so the driver's pointers may still name it; SPI, DMA and the handlers must be off.
        for name in ('spi_control', 'tx_config', 'rx_config'):
            s = configured(1)
            setattr(s, name, 1)
            self.assertEqual(self.check(s, 3), LIFECYCLE, name)
        for i in range(4):
            s = configured(1)
            s.interrupts[i].index = 1
            self.assertEqual(self.check(s, 3), IRQ, i)
        s = configured(1)
        for name in ('active_request', 'queue_head', 'deferred_head', 'deferred_tail', 'tx_pending', 'rx_pending'):
            setattr(s, name, 1)
        self.assertEqual(self.check(s, 3), OK)
        self.assertEqual(self.check(configured(1, True), 3), LIFECYCLE)  # an open link is not quiet

    def test_reopening_requires_single_retained_gpio_callback_per_pin(self):
        for role in (0, 1):
            for count in (0, 2, 0xFFFFFFFF):
                s = configured(role)
                s.gpio_matches[0] = count
                self.assertEqual(self.check(s), IRQ)
        s = configured(1)
        s.gpio_matches[1] = 0
        self.assertEqual(self.check(s), IRQ)
        s = configured(1)
        s.gpio_slots = 257
        self.assertEqual(self.check(s), IRQ)

    def test_gpio_vector_location_l1_scratch_or_sdram_only(self):
        # A device run refused it because the vector (L1 scratch 0x11b00000) failed an SDRAM-only check.
        for role in (0, 1):
            for table, expected in (
                (0x11B00000, OK),
                (0x880A0000, OK),
                (0x11B01FF0, IRQ),
                (0x11A00000, IRQ),
                (0x11900000, IRQ),
                (0x11B00002, IRQ),
            ):
                s = configured(role)
                s.gpio_table = table
                self.assertEqual(self.check(s), expected, (role, hex(table)))

    def test_exact_irq_handler_context_and_common_gpio_vector_required(self):
        for role in (0, 1):
            for index in range(4):
                for field, value in (
                    ('index', 0),
                    ('index', 96),
                    ('handler', 0x889F64D0),
                    ('context', 0),
                    ('control', 1),
                ):
                    s = configured(role, True)
                    if field == 'handler' and s.interrupts[index].handler == value:
                        value ^= 2
                    setattr(s.interrupts[index], field, value)
                    self.assertEqual(self.check(s, 1), IRQ, (role, index, field))
            s = configured(role)
            s.interrupts[4].handler = 0
            self.assertEqual(self.check(s), IRQ)
        s = configured(1)
        s.interrupt_mask = 0
        self.assertEqual(self.check(s), IRQ)

    def test_drain_waits_for_reply_callback_and_all_queues(self):
        for role in (0, 1):
            s = configured(role, True)
            s.released = 1
            self.assertEqual(self.check(s, 2), OK)
            for field in (
                'active_request',
                'queue_head',
                'queue_tail',
                'deferred_head',
                'deferred_tail',
                'pending_request',
                'tx_pending',
            ):
                probe = copy.deepcopy(s)
                setattr(probe, field, 1)
                self.assertEqual(self.check(probe, 2), WAITING, (role, field))
        s = configured(0, True)
        self.assertEqual(self.check(s, 2), WAITING)
        s.released = 1
        s.driver_phase = 1
        self.assertEqual(self.check(s, 2), WAITING)
        s.driver_phase = 0
        s.rx_pending = 1
        self.assertEqual(self.check(s, 2), OK)

    def test_command_requests_cannot_be_confused_with_transfer_or_install_selects(self):
        is_command = self.lib.command_request
        ack = self.lib.command_ack
        tag = 0x434D
        for item in (0x03, 0x10, 0x11, 0x13, 0x2F, 0x3F, 0x64, 0xFF):
            for seq in (0, 1, 0xFF):
                value = tag << 16 | item << 8 | seq
                self.assertTrue(is_command(0x18, value, 0), hex(value))
                self.assertFalse(is_command(0x18, value, 1))  # a second argument is not a command
                for op in (1, 7, 8, 9, 10, 0x11, 0x12, 0x19):
                    self.assertFalse(is_command(op, value, 0), (op, hex(value)))
                self.assertEqual(ack(value), value ^ 0xFFFFFFFF)
                self.assertNotIn(ack(value), (0, 1, 2))  # never a select result (ok, declined, veto)
        # The image transfer selects 1 and restores 0; b's install selects partition 0, 1 or 2;
        # the keepalive tag and neighbours of the command tag are not commands either.
        for value in (0, 1, 2, 3, 0xFFFF, 0x4B410001, 0x434C1001, 0x434E1001, 0xFFFFFFFF):
            self.assertFalse(is_command(0x18, value, 0), hex(value))

    def test_host_cannot_claim_live_services_or_handoff(self):
        ready, begun, ready_after = self.lib.host_session()
        self.assertFalse(ready)
        self.assertEqual(begun, UNAVAILABLE)
        self.assertFalse(ready_after)


if __name__ == '__main__':
    unittest.main()
