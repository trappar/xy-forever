#!/usr/bin/env python3
"""Put the XY Forever menu through its paces (#415) with no hands, and time each operation by the device's frame log
(target/diag/frame_log.hpp, `xyf-host frames`): its duration, the frames sent, the worst frame interval, the worst
input gap, the hitches (input gaps over 50 ms) and, for a key, the time from the key to the frame that showed it.

It never boots a firmware. A boot plan (a pack on or off, a base's content switch) runs as a resumed plan (#291): the
plan's record says "running" and the device restarts into the menu, which finishes the plan and stays there instead
of booting. Keys only for the menu's own navigation (pages, a setting, the base pick); m4 and PLAY are never sent.
Every pack and base change it makes it undoes; the pack's .tfw goes through the inbox. Exit 1 when an operation
failed (the table still lists the others).

  uv run -m xyf_dev.device_session --name 415-paces --wait 1800 --timeout 1800 -- \\
      uv run scripts/device/paces.py --pack opxy_content_snaps_1_0_0.tfw --json build/paces.json
  uv run -m xyf_dev.sim --fresh stock --state build/sim-fresh &   # then, once it listens:
  uv run scripts/device/paces.py --sim 127.0.0.1:7341,7342 --ops first-start

first-start waits for this boot's own first start (a fresh install: the simulator's --fresh, or a device just
installed); first-start-resume, opt-in, sets the setup's record "running" and restarts into the menu, which runs
the setup again, each step skipping what is done.
"""

import argparse
import json
import struct
import sys
import time
from pathlib import Path

from xy_forever import device_client, device_jobs, host_write, menu_log
from xy_forever import package_store as store
from xy_forever import usb_proto as P
from xyf_dev.host import census, host_probe, pack_change
from xyf_dev.host.xyf_host import KEYS

XYF = '/yaffs2/xy-forever'
PLAN_RECORD = XYF + '/converged.json'  # target/boot/converge.hpp mark_path, plan_running_text
PLAN_RUNNING = b'{"schema":"xy-forever.converged","schema_version":1,"plan":"running"}\n'
SETUP_RECORD = XYF + '/onboarding.json'  # setup_path, setup_running_text
SETUP_RUNNING = b'{"schema":"xy-forever.onboarding","schema_version":1,"state":"running"}\n'
SETTINGS = XYF + '/settings.json'
POLL_S = 0.25  # how often a running operation is read (its job, the frame log)
SETTLE_S = 1.0  # after a key: the menu's redraw and anything it starts
PLAN_S = 900.0  # a plan's bound (a content switch, a pack import)
READ_BYTES = 4 << 20  # the transfer's read back
HOME_ROWS = 5  # knob 1 back this often reaches home's first row (it stops there)
NEVER = {'m4', 'play', 'track4'}  # boot keys: never sent
DEFAULT_OPS = (
    'page-firmware',
    'page-content',
    'page-settings',
    'page-section',
    'setting',
    'base-switch',
    'transfer',
    'pack-import',
    'pack-on',
    'pack-off',
)
OPS = DEFAULT_OPS + ('first-start', 'first-start-resume')
START_S = 120.0  # a plan or setup that has not begun by then never will


class Failed(Exception):
    pass


class Skip(Exception):
    pass


class NoLog(Exception):
    """The device runs a build without the frame log (the product): nothing to measure."""


def window(before, reads, keyed=False):
    """The frame log over an operation: before, the read at its start; reads, every read during and after it (one
    boot). Returns {frames, passes, hitches, lost (long intervals the reads missed), frame and input: {worst (ms, or
    the worst histogram bucket when no interval reached the ring), histogram}, key_ms (keyed: from the last key to the
    frame that showed it)}."""
    after = reads[-1]
    seen, lost, last = {}, 0, before
    for f in reads:
        lost += max(0, f['entries'] - last['entries'] - census.FRAME_RING)
        for e in f['recent']:
            if e['n'] >= before['entries']:
                seen[e['n']] = e
        last = f
    out = dict(
        frames=after['frame']['count'] - before['frame']['count'],
        passes=after['input']['count'] - before['input']['count'],
        hitches=after['hitches'] - before['hitches'],
        lost=lost,
    )
    for kind in ('frame', 'input'):
        histogram = [a - b for a, b in zip(after[kind]['histogram'], before[kind]['histogram'])]
        gaps, laps = [], []
        for e in seen.values():
            if e['kind'] != kind:
                continue
            if kind == 'input':
                laps.append('%d %s' % (e['gap_ms'], e.get('lap', '-')))  # #416: where each long pass went
            # a frame interval that began before the operation (a still screen until its first frame) is not its own
            if kind == 'frame' and e['at_ms'] - e['gap_ms'] <= before['frame']['at_ms']:
                histogram[census.frame_bucket(e['gap_ms'])] -= 1
                continue
            gaps.append(e['gap_ms'])
        out[kind] = dict(
            worst=max(gaps) if gaps else host_probe.worst(histogram),
            histogram=histogram,
        )
        if laps:
            out[kind]['laps'] = laps
    out['key_ms'] = after['key_latency_last_ms'] if keyed and out['frames'] else None
    return out


def seconds_text(s):
    return '-' if s is None else '%.2f' % s


def worst_text(w):
    return '%d ms' % w if isinstance(w, int) else w


class Paces:
    def __init__(self, opts, out=print):
        self.opts, self.out = opts, out
        self.dev = None
        self.results = []
        self.pack = None  # the pack this run imported (deleted at the end, on or off)

    # -- the device ------------------------------------------------------------------------------------------------
    def connect(self):
        self.dev, _, text = device_client.connect(self.opts.timeout)
        return P.Hello(text)

    def pause(self, seconds):
        device_client.pause(seconds)

    def frames(self):
        f = host_probe.frame_log(self.dev)
        if f['version'] >= 3:
            return f
        if self.opts.sim:  # the simulator draws no frames: durations and plans only
            return census.empty_log(f)
        raise NoLog(census.NO_FRAME_LOG)

    def key(self, name):
        if name in NEVER:
            raise AssertionError('paces never sends %s' % name)
        for pressed in (1, 0):
            code, _ = self.dev.call(P.KEY, struct.pack('<II', KEYS[name], pressed))
            if code:
                raise Failed('key %s: %s' % (name, P.status_name(code)))
            self.pause(0.05)

    def converge_state(self):
        """menu.converge's report; busy (#413: a plan's pack import holds the menu's answers) counts as running."""
        code, f = device_jobs.converge(self.dev, 0)
        if code == P.ids.S_BUSY:
            return dict(state=1, reason='')
        if code or f is None:
            raise Failed('menu.converge: %s' % P.status_name(code))
        return f

    def menu_lines(self):
        code, _, _, lines = menu_log.live(self.dev)
        return lines if not code else []

    def preflight(self):
        """The menu is up on a build with the frame log, nothing runs."""
        f = self.frames()
        state = self.converge_state()
        if state['state'] == 1:
            raise Failed('a plan is running: not started')
        code, job = device_jobs.job_status(self.dev)
        if not code and job and job.get('state') == 1:
            raise Failed('a job is running (%s): not started' % job.get('detail'))
        return f

    def home(self):
        """m1 (back), knob 1 to home's first row. Never m4."""
        self.key('m1')
        self.key('m1')
        for _ in range(HOME_ROWS):
            self.key('knob1-')
        self.pause(SETTLE_S)

    def write(self, path, data):
        """Sent again while the device answers busy (a write window closing after the last operation)."""
        code = store.unless_busy(self.dev, lambda: (host_write.put(self.dev, data, path, say=lambda _: None),))[0]
        if code:
            raise Failed('could not write %s: %s' % (path, P.status_name(code)))

    def read_text(self, path):
        code, data = self.dev.read_all(path, limit=4096)
        return data.decode('utf-8', 'replace') if not code else None

    def restart_into_menu(self):
        """device.reboot to the menu (never the OS), then connect again."""
        code, _ = self.dev.call(P.REBOOT, struct.pack('<I', 2))
        if code:
            raise Failed('reboot: %s' % P.status_name(code))
        self.dev.t.close()
        self.pause(1.0)
        self.connect()

    # -- measuring ---------------------------------------------------------------------------------------------------
    def measure(self, name, run, note='', keyed=False):
        """Runs run(poll) between two frame log reads (poll(): one more read while it runs); one result row."""
        self.out('-- %s' % name)
        before = self.preflight()
        reads = []

        def poll():
            reads.append(self.frames())

        start = time.monotonic()
        run(poll)
        seconds = time.monotonic() - start
        poll()
        row = dict(name=name, seconds=round(seconds, 2), note=note, **window(before, reads, keyed))
        if keyed:  # a key's duration: until the frame that showed it (the settle after it is the window)
            row['seconds'] = row['key_ms'] / 1000.0 if row['key_ms'] is not None else None
        self.results.append(row)
        self.out(self.row_text(row))
        return row

    def keys(self, name, keys):
        def run(poll):
            for k in keys:
                self.key(k)
            self.pause(SETTLE_S)
            poll()

        return self.measure(name, run, keyed=True)

    def plan(self, name, note, record=PLAN_RECORD, text=PLAN_RUNNING, marker='plan: unfinished'):
        """A resumed plan (or setup): its record, a restart into the menu, then until it ends (record None: this boot's
        own). The frame log restarts with the boot: the window is from the menu's first answer to the plan's end."""
        self.out('-- %s' % name)
        if record:
            self.settled()
            self.write(record, text)
            self.restart_into_menu()
        before, reads = self.frames(), []
        start, seen = time.monotonic(), False
        while True:
            state = self.converge_state()
            reads.append(self.frames())
            if state['state'] == 1:
                seen = True
            elif seen or (state['state'] in (0, 2) and any(marker in line for line in self.menu_lines())):
                break
            if time.monotonic() - start > (PLAN_S if seen else START_S):
                raise Failed(
                    '%s: %s after %d s' % (name, 'still running' if seen else 'not begun', time.monotonic() - start)
                )
            self.pause(POLL_S)
        lines = self.menu_lines()
        began = next((line_ms(line) for line in lines if marker in line), None)
        if began is None:
            raise Failed('%s: the menu did not run it (no "%s" line)' % (name, marker))
        if state['state'] == 2 or any('plan: ended' in line for line in lines):
            raise Failed('%s: %s' % (name, state['reason'] or 'the plan failed'))
        # the read that saw it end (the simulator measures no passes: the plan's last menu log line)
        ended = max(reads[-1]['input']['at_ms'], line_ms(lines[-1]))
        steps = [line.split(' ', 2)[2] for line in lines if ' plan: step ' in line or ' setup: step ' in line]
        row = dict(
            name=name,
            seconds=round((ended - began) / 1000.0, 2),
            note=note,
            steps=steps,
            **window(before, reads),
        )
        self.results.append(row)
        self.out(self.row_text(row))
        return row

    def settled(self):
        """The saved inputs written (a pick, a pack change waits for a quiet moment): a restart before would lose it."""
        start = time.monotonic()
        while time.monotonic() - start < 30:
            code, f = pack_change.saved(self.dev)
            if not code and f['saving'] != 1:
                return
            self.pause(0.25)
        raise Failed('the saved inputs were not written in 30 s')

    def row_text(self, r):
        return '%-28s %8s s  %5d frames  worst frame %-8s  worst input %-8s  hitches %3d%s%s' % (
            r['name'],
            seconds_text(r['seconds']),
            r['frames'],
            worst_text(r['frame']['worst']),
            worst_text(r['input']['worst']),
            r['hitches'],
            '  key->frame %d ms' % r['key_ms'] if r.get('key_ms') is not None else '',
            '  (%d intervals not read)' % r['lost'] if r['lost'] else '',
        ) + ''.join('\n    input %s ms' % lap for lap in r['input'].get('laps', ()))

    # -- operations --------------------------------------------------------------------------------------------------
    def op_page(self, which):
        """From home's first row: Firmware (that row), Content (the next), Settings (the last), a Settings section's
        own page (Settings, then knob 1's push): the push that opens it timed."""
        self.home()
        before = {'page-firmware': [], 'page-content': ['knob1+'], 'page-settings': ['knob1+'] * HOME_ROWS}
        for k in before.get(which, ['knob1+'] * HOME_ROWS + ['click1']):
            self.key(k)
        self.pause(SETTLE_S)
        self.keys(which, ['click1'])
        self.home()

    def op_setting(self):
        """Settings, the screen section, the screen saver's value one step and back (applied at once, saved later)."""
        before = self.read_text(SETTINGS) or ''
        at_end = '"saver":"off"' in before.replace(' ', '')
        self.home()
        for _ in range(HOME_ROWS):
            self.key('knob1+')
        self.key('click1')
        for _ in range(2):
            self.key('knob1+')  # from start-up past usb to screen: the saver's row
        self.pause(SETTLE_S)
        first, second = ('knob3-', 'knob3+') if at_end else ('knob3+', 'knob3-')
        self.keys('setting', [first])
        self.keys('setting (back)', [second])
        self.home()

    def saved_base(self):
        """The saved base (config.get; asked again while a write settles)."""
        start = time.monotonic()
        while True:
            code, f = pack_change.saved(self.dev)
            if not code:
                return f['base']
            if code != P.ids.S_BUSY or time.monotonic() - start > 30:
                raise Failed('config.get: %s' % P.status_name(code))
            self.pause(0.5)

    def pick(self, name, target=None):
        """Home's knob 2 on the firmware row picks the next base (target: until that one is saved): (from, to)."""
        base = first = self.saved_base()
        self.home()
        for turn in ('knob2+', 'knob2-') * (4 if target else 1):
            row = self.keys(name, [turn])
            picked = self.saved_base()
            if picked != base and (target is None or picked == target):
                return first, picked
            self.results.remove(row)  # the end of the list (nothing picked), or not the one wanted yet
            base = picked
        raise Skip('no other base' if target is None else 'base %s not picked' % target)

    def op_base_switch(self):
        """Home's knob 2 picks the other base (saved), the plan switches the content; then back."""
        base, picked = self.pick('base pick')
        self.plan('base switch (content)', '%s to %s' % (base, picked))
        self.pick('base pick (back)', base)
        self.plan('base switch (back)', '%s to %s' % (picked, base))

    def pack_ids(self):
        code, entries = self.dev.list_dir(pack_change.RETAINED)
        return set() if code else {raw.decode() for kind, _, raw in entries if kind == 1}

    def op_transfer(self):
        data = self.opts.pack.read_bytes()
        target = pack_change.INBOX + '/' + self.opts.pack.name

        def put(poll):
            if host_write.put(self.dev, data, target, say=lambda _: None):
                raise Failed('the transfer failed')

        row = self.measure('usb transfer (write)', put)
        row['note'] = '%.1f MiB at %.0f KiB/s' % (len(data) / 2**20, len(data) / 1024 / max(row['seconds'], 0.01))

        def get(poll):
            code, _ = self.dev.read_all(target, limit=READ_BYTES)
            if code != P.STATUS_NAMES.index('too_large') and code:
                raise Failed('the read failed: %s' % P.status_name(code))

        row = self.measure('usb transfer (read)', get)
        row['note'] = '%.1f MiB at %.0f KiB/s' % (READ_BYTES / 2**20, READ_BYTES / 1024 / max(row['seconds'], 0.01))

    def packs_now(self):
        """The packs on the device: kept off (xy-forever/packs) or on (content/dlc)."""
        return self.pack_ids() | set(pack_change.enabled(self.dev))

    def change_pack(self, action, name):
        """A pack change saved the user's way (config.set, as the Content page and the web app save it)."""
        code, why = pack_change.edit(self.dev, action, name)
        if code:
            raise Failed('pack %s %s: %s %s' % (action, name, P.status_name(code), why))

    def op_pack_import(self):
        """#413: the user's way: the .tfw in the inbox (a serial write standing in for MTP, unless the transfer put it
        there), turned on (a save), then the boot plan imports and links it; the row's note has the import step's time."""
        name = self.opts.pack.name
        code, entries = self.dev.list_dir(pack_change.INBOX)
        if code or name.encode() not in {raw for _, _, raw in entries}:
            if host_write.put(
                self.dev, self.opts.pack.read_bytes(), pack_change.INBOX + '/' + name, say=lambda _: None
            ):
                raise Failed('the .tfw write failed')
        before = self.packs_now()
        self.change_pack('enable', name)
        row = self.plan('pack import (boot plan)', name)
        lines = self.menu_lines()
        # #418: the step's label names the pack (its name once known, else "a content pack"), never the .tfw
        began = [line_ms(x) for x in lines if ' plan: step | ' in x and '| Importing ' in x]
        ended = [line_ms(x) for x in lines if ' plan: done | Importing ' in x]
        if began and ended:
            row['note'] = '%s, import step %.2f s' % (name, (ended[-1] - began[-1]) / 1000.0)
            self.out('   %s' % row['note'])
        new = self.packs_now() - before
        if len(new) != 1:
            raise Failed('the import left %s' % (sorted(new) or 'no pack'))
        self.pack = new.pop()

    def op_pack(self, on):
        if not self.pack:
            raise Skip('no imported pack (pack-import first)')
        self.change_pack('enable' if on else 'disable', self.pack)
        self.plan('boot plan: pack %s' % ('on' if on else 'off'), self.pack)

    def cleanup_pack(self):
        """The imported pack deleted (a mark, then a plan: its folder, records and blobs go); the .tfw out of the
        inbox if the import did not use it up."""
        if self.pack:
            self.change_pack('delete', self.pack)
            self.plan('cleanup: pack delete', self.pack)
            self.out('cleanup: pack %s deleted' % self.pack)
        if self.opts.pack:
            self.dev.change(P.ids.DELETE_FILE, pack_change.INBOX + '/' + self.opts.pack.name)

    def run(self, ops):
        hello = self.connect()
        self.out('device: %s' % hello.describe().splitlines()[0])
        self.frames()  # NoLog before anything changes
        failed, start_base = [], None
        if self.opts.base and self.saved_base() != self.opts.base:  # the operations on that base, then back
            start_base, picked = self.pick('base pick', self.opts.base)
            self.plan('base switch (content)', '%s to %s' % (start_base, picked))
        for op in ops:
            try:
                if op.startswith('page-'):
                    self.op_page(op)
                elif op == 'setting':
                    self.op_setting()
                elif op == 'base-switch':
                    self.op_base_switch()
                elif op == 'transfer':
                    self.need_pack()
                    self.op_transfer()
                elif op == 'pack-import':
                    self.need_pack()
                    self.op_pack_import()
                elif op in ('pack-on', 'pack-off'):
                    self.op_pack(op == 'pack-on')
                elif op == 'first-start':  # this boot's own (a fresh install)
                    self.plan('first start', 'this boot', None, None, 'setup: due')
                elif op == 'first-start-resume':
                    self.plan('first start (resumed)', 'its record running', SETUP_RECORD, SETUP_RUNNING, 'setup: due')
            except Skip as why:
                self.out('skipped %s: %s' % (op, why))
            except (Failed, OSError, ValueError) as error:  # store.StoreError is an OSError
                self.out('FAILED %s: %s' % (op, error))
                failed.append(op)
        try:
            self.cleanup_pack()
            if start_base:
                self.pick('base pick (back)', start_base)
                self.plan('base switch (back)', '%s to %s' % (self.opts.base, start_base))
            self.home()
        except (Failed, OSError, ValueError) as error:
            self.out('FAILED cleanup: %s' % error)
            failed.append('cleanup')
        return failed

    def need_pack(self):
        if not self.opts.pack:
            raise Skip('no --pack')


def line_ms(line):
    """A menu log line's time (`b<boot> <s>.<ms> text`) in ms."""
    s, _, ms = line.split(' ', 2)[1].partition('.')
    return int(s) * 1000 + int(ms)


def table(results):
    """The results as a Markdown table."""
    rows = [
        '| Operation | Duration | Frames | Worst frame | Worst input gap | Hitches | Key to frame | Note |',
        '|---|---|---|---|---|---|---|---|',
    ]
    for r in results:
        rows.append(
            '| %s | %s s | %d | %s | %s | %d | %s | %s |'
            % (
                r['name'],
                seconds_text(r['seconds']),
                r['frames'],
                worst_text(r['frame']['worst']),
                worst_text(r['input']['worst']),
                r['hitches'],
                '%d ms' % r['key_ms'] if r.get('key_ms') is not None else '',
                r.get('note', ''),
            )
        )
    return '\n'.join(rows)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--sim', metavar='HOST:PORT,CONTROL', help='the device simulator instead of the USB port')
    parser.add_argument(
        '--ops',
        default=','.join(DEFAULT_OPS),
        help='comma list, in order (default: all but first-start*): ' + ', '.join(OPS),
    )
    parser.add_argument('--pack', type=Path, help='a sound pack .tfw (transfer, pack-import, pack-on, pack-off)')
    parser.add_argument('--base', help='run on this base (picked and switched to first, back at the end)')
    parser.add_argument('--json', help='write the results here')
    parser.add_argument('--timeout', type=float, default=120.0, help='connecting, after a restart too')
    opts = parser.parse_args(argv)
    ops = [op for op in opts.ops.split(',') if op]
    unknown = [op for op in ops if op not in OPS]
    if unknown:
        parser.error('unknown operation %s' % ', '.join(unknown))
    if opts.sim:
        device_client.SIM = opts.sim
    paces = Paces(opts)
    try:
        failed = paces.run(ops)
    except NoLog as error:
        print('paces: %s' % error, file=sys.stderr)
        return 2
    print()
    print(table(paces.results))
    if opts.json:
        with open(opts.json, 'w') as f:
            json.dump(dict(results=paces.results, failed=failed), f, indent=1)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
