"""The inner image: the stock OS with the reporter added (its heap trimmed, the hook patched, the report fixture
and the census slot loaded below it), the check that nothing else changed, and the layout both rely on."""

import struct

from xy_forever.ldr import parse_ldr, validate_memory
from xyf_dev.build.build_formats import Firmware, header, parse_stream, require
from xyf_dev.build.outer import ALLOWED, PROTECTED
from xyf_dev.build.probe_report import report_only_fixture

# Layout names (historical): "reporter" is the small program added to the stock OS
# image that writes the cold report to storage, "carry" the report slot it reads,
# "census" the cold memory snapshot stored below it, "module" the cold-time code.
HEAP_BASE, HEAP_BYTES = 0x8C0D0380, 0x1400000
REPORTER, CARRY, END = 0x8D4CE380, 0x8D4CF380, 0x8D4D0380
HOOK = 0x8D506A02
MODULE = 0x8AB00000
# Wide product layout (target/boot/cold_layout.hpp; build 171): a 512 KiB code window
# 0x8ab00000..0x8ab80000, then the 16 KiB stack to 0x8ab84000. The whole reservation lies in
# FREE_GAP (check_memory_map). Every mode uses it.
WIDE_STACK, WIDE_STACK_END = 0x8AB80000, 0x8AB84000
PROBE_PROTECTED = tuple(r for r in PROTECTED if r != (0x8A000000, 0x8A810000)) + (
    (0x8A000000, 0x8A800000),
    (MODULE, WIDE_STACK_END),
    (CARRY, END),
)  # the inner OS never loads either layout
# Census (Test017): cold memory snapshot carried below the reporter (every mode).
CENSUS_BYTES = 0x110000
CENSUS_MAX = 0x400000


def branch(site, destination):
    delta = destination - site
    require(delta % 2 == 0 and -(1 << 24) <= delta < (1 << 24), 'Branch range')
    units = (delta // 2) & 0xFFFFFF
    return struct.pack('<2H', 0xE200 | (units >> 16), units & 65535)


def patches(reserve=REPORTER):
    before = struct.pack('<4H', 0xDA01, HEAP_BYTES >> 16, HEAP_BYTES & 65535, 0)
    size = reserve - HEAP_BASE
    after = struct.pack('<4H', 0xDA01, size >> 16, size & 65535, 0)
    return [
        (0x8D4D03BA, before, after),
        (0x8D4D03D4, before, after),
        (HOOK, bytes.fromhex('c66cbb05'), branch(HOOK, REPORTER)),
    ]


def stored_offset(stock, address, count):
    covering = [
        r
        for r in parse_stream(stock)
        if not r.ignored and r.length and address < r.address + r.length and r.address < address + count
    ]
    require(len(covering) == 1, 'Patch is overlapped or crosses a record')
    record = covering[0]
    require(
        not record.fill and record.address <= address and address + count <= record.address + record.length,
        'Patch is not stored',
    )
    return record.offset + 16 + address - record.address


def heap_record(stock):
    overlaps = [
        r
        for r in parse_stream(stock)
        if not r.ignored and r.length and r.address < END and REPORTER < r.address + r.length
    ]
    require(len(overlaps) == 1, 'Reservation overlaps multiple stock records')
    record = overlaps[0]
    require(
        record.flags == 0x104 and record.address == HEAP_BASE and record.length == HEAP_BYTES and record.argument == 0,
        'Unexpected stock heap FILL',
    )
    return record


def inner_image(stock, reporter, initial_report=None, dump_bytes=0):
    require(0 < len(reporter) <= CARRY - REPORTER, 'Reporter exceeds 4 KiB')
    require(0 <= dump_bytes <= CENSUS_MAX and dump_bytes % 4 == 0, 'Census reservation')
    reserve = REPORTER - dump_bytes
    heap = heap_record(stock)
    edited = bytearray(stock)
    for address, before, after in patches(reserve):
        offset = stored_offset(stock, address, len(before))
        require(stock[offset : offset + len(before)] == before, 'Stock patch preimage differs')
        edited[offset : offset + len(after)] = after
    # Crucial: the original 20 MiB heap FILL would erase the cold report.
    # Trim it before adding the reporter; never add a FILL for the carry tail.
    edited[heap.offset : heap.offset + 16] = header(0x104, HEAP_BASE, reserve - HEAP_BASE, 0)
    at = parse_stream(stock)[-1].offset
    added = header(4, REPORTER, len(reporter), 0) + reporter
    if initial_report is not None:
        require(initial_report == report_only_fixture(), 'Unexpected report fixture')
        added += header(4, CARRY, len(initial_report), 0) + initial_report
    if dump_bytes:
        # Zero preimage for the cold census; excluded from the OS heap above.
        added += header(4, reserve, dump_bytes, 0) + bytes(dump_bytes)
    result = edited[:at] + added + edited[at:]
    result[:16] = header(0x5004, 0x11A00000, 0, len(result) - 16)
    return bytes(result)


def verify_inner(stock, inner, reporter, initial_report=None, dump_bytes=0):
    old, new = parse_stream(stock), parse_stream(inner)
    reserve = REPORTER - dump_bytes
    additions = 1 + (initial_report is not None) + bool(dump_bytes)
    require(len(new) == len(old) + additions, 'Unexpected inner record count')
    require(inner[:16] == header(0x5004, old[0].address, 0, len(inner) - 16), 'Inner FIRST entry changed')
    at = old[-1].offset
    added = new[-1 - additions]
    require(
        added.offset == at and added.flags == 4 and added.address == REPORTER and added.length == len(reporter),
        'Unexpected reporter record',
    )
    require(inner[at + 16 : at + 16 + len(reporter)] == reporter, 'Reporter bytes differ')
    added_bytes = 16 + len(reporter)
    if initial_report is not None:
        require(initial_report == report_only_fixture(), 'Unexpected report fixture')
        fixture = new[-2 - bool(dump_bytes)]
        require(
            fixture.flags == 4
            and fixture.address == CARRY
            and fixture.length == len(initial_report)
            and inner[fixture.offset + 16 : fixture.offset + 16 + fixture.length] == initial_report,
            'Report fixture record differs',
        )
        added_bytes += 16 + len(initial_report)
    if dump_bytes:
        dump = new[-2]
        require(
            dump.flags == 4
            and dump.address == reserve
            and dump.length == dump_bytes
            and not any(inner[dump.offset + 16 : dump.offset + 16 + dump_bytes]),
            'Census slot differs',
        )
        added_bytes += 16 + dump_bytes
    restored = bytearray(inner[:at] + inner[at + added_bytes :])
    restored[:16] = stock[:16]
    heap = heap_record(stock)
    require(
        restored[heap.offset : heap.offset + 16] == header(0x104, HEAP_BASE, reserve - HEAP_BASE, 0),
        'Heap FILL not trimmed',
    )
    restored[heap.offset : heap.offset + 16] = stock[heap.offset : heap.offset + 16]
    mapped = Firmware(inner)
    for address, before, after in patches(reserve):
        offset = stored_offset(stock, address, len(before))
        require(
            restored[offset : offset + len(after)] == after and mapped.read(address, len(after)) == after,
            'Patch differs',
        )
        restored[offset : offset + len(before)] = before
    require(bytes(restored) == stock, 'Unexpected changes outside diagnostic edits')
    require(mapped.read(REPORTER, len(reporter)) == reporter, 'Final reporter mapping differs')
    carry_writes = [r for r in new if not r.ignored and r.length and r.address < END and CARRY < r.address + r.length]
    require(
        carry_writes == ([] if initial_report is None else [new[-2 - bool(dump_bytes)]]), 'Unexpected carry write/fill'
    )
    protected = PROBE_PROTECTED if initial_report is None else tuple(r for r in PROBE_PROTECTED if r != (CARRY, END))
    validate_memory(parse_ldr(inner), ALLOWED, protected)
    return dict(
        exact_stock_reconstruction=True,
        carry_range_never_written=initial_report is None,
        writer_fixture_loaded=initial_report is not None,
        heap_fill_trimmed=True,
        original_entry_preserved=True,
        patch_addresses=[hex(p[0]) for p in patches()],
    )
