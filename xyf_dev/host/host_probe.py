"""What the menu observed, for xyf_host.py: its raw input events, its frame times, free storage, the battery.

All read-only: the events and frame times come from diag.status (blocks INP1, FRM1), the free space from
storage.space, the battery from battery.get.
"""

import struct
import time

from xy_forever import usb_proto as P

from . import census, host_inventory

WATCH_S = 0.2  # inputs --watch: the pause between two diag.status reads
FRAMES_WATCH_S = 1.0  # frames --watch: a line a second


def say(line):
    """print, flushed: a redirected --watch shows each event as it comes."""
    print(line, flush=True)


def configure(sub):
    inputs = sub.add_parser(
        'inputs', help="the menu's last 32 raw key events and knob records, oldest first (diag.status, read-only)"
    )
    inputs.add_argument('--watch', action='store_true', help='keep reading: print each new event (Ctrl-C ends)')
    frames_cmd = sub.add_parser(
        'frames',
        help="the menu's frame times: draw, present, the display DMA; frame intervals, input gaps, hitches "
        '(diag.status, read-only)',
    )
    frames_cmd.add_argument(
        '--watch', action='store_true', help='keep reading: each new long interval, and a line a second (Ctrl-C ends)'
    )
    sub.add_parser(
        'space', help='free bytes on the system (/yaffs2) and user (/fat32) storage (storage.space, read-only)'
    )
    sub.add_parser(
        'battery', help="the battery and which way the power goes, the menu's last reading (battery.get, read-only)"
    )


def blocks(body):
    """diag.status's blocks: {magic: data} (the first of each)."""
    out, at = {}, 0
    while at + 8 <= len(body):
        magic, size = struct.unpack_from('<II', body, at)
        out.setdefault(magic, body[at + 8 : at + 8 + size])
        at += 8 + size
    return out


def read_status(dev):
    code, body = dev.call(P.STATUS)
    if code:
        raise OSError('diag.status: %s' % P.status_name(code))
    return blocks(body)


def input_log(dev):
    log = census.input_events(read_status(dev).get(census.INPUT_MAGIC, b''))
    if log is None:
        raise OSError('this build has no input log (diag.status block INP1)')
    return log


def inputs(dev, watch, out=say, sleep=time.sleep):
    count, events = input_log(dev)
    out('%d events logged since the menu started%s' % (count, '' if count <= len(events) else ' (the last 32:)'))
    for event in events:
        out(census.input_line(event))
    while watch:
        sleep(WATCH_S)
        newer, events = input_log(dev)
        if newer < count:
            out('(the log started again: a new boot)')
            count = 0
        if newer - count > len(events):
            out('(%d events came faster than this read them)' % (newer - count - len(events)))
        for event in events:
            if event['n'] >= count:
                out(census.input_line(event))
        count = newer
    return 0


def frame_log(dev):
    f = census.frame_time(read_status(dev).get(census.FRAMES_MAGIC, b''))
    if f is None:
        raise OSError('this build reports no frame times this tool reads (diag.status block FRM1, version 2 or 3)')
    return f


def seconds(ms):
    """A device time as the menu log writes it: seconds.ms."""
    return '%d.%03d' % divmod(ms, 1000)


def histogram(counts):
    return '  '.join('%s %d' % (b, n) for b, n in zip(census.FRAME_BUCKETS, counts))


def worst(counts):
    """The highest bucket with a count, as its label ('-': none)."""
    return next((census.FRAME_BUCKETS[i] for i in reversed(range(len(counts))) if counts[i]), '-')


def entry_line(e):
    return '%10s s  %-14s %5d ms%s' % (
        seconds(e['at_ms']),
        'input gap' if e['kind'] == 'input' else 'frame interval',
        e['gap_ms'],
        '  (%s)' % e['lap'] if e['kind'] == 'input' and e.get('lap', '-') != '-' else '',
    )


def started(f):
    """f's counters at zero (a new boot: everything since counts)."""
    zero = {k: dict(f[k], count=0, histogram=[0] * len(census.FRAME_BUCKETS)) for k in ('frame', 'input')}
    return dict(f, entries=0, hitches=0, **zero)


def frames(dev, watch=False, out=say, sleep=time.sleep):
    f = frame_log(dev)
    if not f['presents']:
        out('no frame measured yet (the menu has not drawn)')
    else:
        out('frames measured: %d' % f['presents'])
        for name, label in (
            ('draw', 'draw (480x216 repaint + cache flush)'),
            ('transfer', 'transfer (the stock send, until its DMA ends)'),
            ('present', 'present (all of it: wait + draw + transfer)'),
        ):
            out(
                '%-46s last %6d us  min %6d us  max %6d us'
                % (label, f[name + '_last_us'], f[name + '_min_us'], f[name + '_max_us'])
            )
        out(
            '%-46s last %6d us  max %6d us'
            % ('of that, a DMA still running at entry', f['wait_last_us'], f['wait_max_us'])
        )
        # present() is synchronous end to end: the menu loop does nothing else meanwhile, so a frame costs all of it.
        period = f['present_max_us']
        out(
            'a frame costs the whole present, the loop blocked: at most %.0f frames/s (%d us each)'
            % (1e6 / period, period)
        )
    if f['version'] < 3:
        out(census.NO_FRAME_LOG)
        return 1 if watch else 0
    for name, label in (('frame', 'frame interval (sent to sent)'), ('input', 'input gap (key poll to key poll)')):
        s = f[name]
        out(
            '%-46s last %6d ms  max %6d ms  (%d intervals)' % (label, s['last_ms'], s['max_ms'], max(s['count'] - 1, 0))
        )
        out('  ' + histogram(s['histogram']))
    out('hitches (input gaps over %d ms): %d' % (census.HITCH_MS, f['hitches']))
    out('key to frame: last %d ms  max %d ms' % (f['key_latency_last_ms'], f['key_latency_max_ms']))
    out('intervals over %d ms, menu-log clock, oldest first (%d so far):' % (census.HITCH_MS, f['entries']))
    for e in f['recent']:
        out(entry_line(e))
    while watch:
        sleep(FRAMES_WATCH_S)
        g = frame_log(dev)
        if g['input']['count'] < f['input']['count']:
            out('(the log started again: a new boot)')
            f = started(g)
        if g['entries'] - f['entries'] > census.FRAME_RING:
            out('(%d intervals came faster than this read them)' % (g['entries'] - f['entries'] - census.FRAME_RING))
        for e in g['recent']:
            if e['n'] >= f['entries']:
                out(entry_line(e))
        delta = {k: [a - b for a, b in zip(g[k]['histogram'], f[k]['histogram'])] for k in ('frame', 'input')}
        out(
            '%10s s  %d frames, %d passes, worst frame %s, worst input %s, hitches +%d'
            % (
                seconds(g['input']['at_ms']),
                g['frame']['count'] - f['frame']['count'],
                g['input']['count'] - f['input']['count'],
                worst(delta['frame']),
                worst(delta['input']),
                g['hitches'] - f['hitches'],
            )
        )
        f = g
    return 0


def space(dev, out=say):
    """Free bytes on each storage."""
    for name, storage in (('system', host_inventory.SYSTEM), ('user', host_inventory.USER)):
        free = host_inventory.free_bytes(dev, storage)
        out('%s: %d bytes free (%.1f MiB)' % (name, free, free / 2**20))
    return 0


def battery(dev, out=say):
    """The menu's last reading, on one line."""
    code, body = dev.call(P.ids.BATTERY_GET, struct.pack('<I', 1))
    if code:
        raise OSError('battery.get: %s' % P.status_name(code))
    if len(body) < 36:
        raise ValueError('short battery.get reply')
    _, known, percent, ma, mv, celsius, supplies, limit, age = struct.unpack_from('<3IiIi3I', body)
    if not known:
        out('battery: not known')
        return 0
    power = 'powers the computer: replug USB' if supplies else 'takes at most %d mA over USB' % limit
    out('battery: %d%%, %+d mA, %d mV, %d C; %s (read %.1f s ago)' % (percent, ma, mv, celsius, power, age / 1000))
    return 0


def command(dev, args):
    try:
        if args.command == 'inputs':
            return inputs(dev, args.watch)
        if args.command == 'frames':
            return frames(dev, args.watch)
        if args.command == 'battery':
            return battery(dev)
        return space(dev)
    except (OSError, ValueError) as error:
        print('%s: %s' % (args.command, error))
        return 1
    except KeyboardInterrupt:
        return 0
