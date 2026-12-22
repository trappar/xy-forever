"""The 360-byte report a census file starts with (census.py). Only older builds wrote these files. No device access."""

import struct
import zlib

SNAPSHOT_FIELDS = (
    'role stock_mounted local_mounted initialized references handle '
    'interrupt_mask source_control vector_index vector_handler vector_context '
    'rsi_control rsi_mask rsi_status rsi_configuration rsi_clock '
    'completion completion_initialized completion_count '
    'adma_control adma_pointer transfer_address transfer_bytes transfer_error '
    'log_callback0 log_callback1 log_callback2 log_callback3 device mounted readonly'
).split()
RESULTS = (
    'ok unavailable identity role lifecycle irq device busy activate mount write_attempt open_handles unmount shutdown'
).split()
READ_RESULTS = (
    'ok unavailable path open seek size range read close directory capacity duplicate display selection'
).split()
STAGES = 'idle captured guarded activated mounted closed failed'.split()
HEAP_RESULTS = 'ok unavailable read layout staging_overlap free_list cursor capacity'.split()
HEAP_FIELDS = 'context count base extent brk next_context cursor free_head free_nodes highest_free_end'.split()
VERSION = 11  # the diagnostic version of every census file


def decode(data):
    if len(data) != 360:
        raise ValueError('Expected a complete 360-byte report')
    words = struct.unpack('<90I', data)
    if words[:3] != (0x32525058, 1, 360):
        raise ValueError('Report magic/version/length differs')
    if words[3] != zlib.crc32(data[:12] + bytes(4) + data[16:]):
        raise ValueError('Report checksum differs')
    if words[11] != 0x53444358 or words[12] != VERSION or words[7] not in (0, 1):
        raise ValueError('Diagnostic ABI or handoff flag differs')

    def label(table, value):
        return table[value] if value < len(table) else 'unknown:' + str(value)

    return dict(
        begin=label(RESULTS, words[4]),
        read=label(READ_RESULTS, words[5]),
        cleanup=label(RESULTS, words[6]),
        safe_handoff=bool(words[7]),
        marker_size=words[8],
        marker_read=words[9],
        marker_mismatches=words[10],
        diagnostic=dict(
            magic=hex(words[11]),
            version=words[12],
            stage=label(STAGES, words[13]),
            result=label(RESULTS, words[14]),
            denied_writes=words[15],
            handles=words[16],
        ),
        before=dict(zip(SNAPSHOT_FIELDS, words[17:48])),
        after=dict(zip(SNAPSHOT_FIELDS, words[48:79])),
        heap_result=label(HEAP_RESULTS, words[79]),
        heap=dict(zip(HEAP_FIELDS, words[80:90])),
    )
