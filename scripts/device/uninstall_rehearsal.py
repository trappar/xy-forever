#!/usr/bin/env python3
"""Uninstall rehearsal loop: the uninstall, the first start after it and its checks, with no hands, on an OP-XY
running the rehearsal build (`mise run build-rehearsal`, then `xyf-host install build/rehearsal --yes-install` and a
restart into the menu). That build's uninstall runs every step and screen of the real one but the stock boot write,
which it skips and logs, then removes /yaffs2/xy-forever/ and restarts into the menu, where the first start runs.

It refuses any other build (HELLO mode=), so it never starts a real uninstall, and it never boots a firmware. The
stock write itself stays covered by the simulator (tests/test_sim_device_uninstall.py) and one hands-on uninstall per
release (docs/operating/at-the-device.md).

Each loop: boot.uninstall_start; its stage lines followed in job.status until the restart; the first start awaited
(onboarding.json "done"); then the checks: the entry of the OS the uninstall restored (OS 1.2.1, or the previous OS
when no stock copy was there: the first start adopts it back from the root os.ldr), the default a library entry, the
content as the default needs it (official, or installed for it), the rehearsal's line in the menu log. settings.json is read before the first loop and written back after each first
start (the first start writes the defaults, whose Ask before USB control would ask the next computer). --screens DIR
keeps the screen at each new stage line (screen.read, PNG), for work on the uninstall's screens. Exit 1 when a loop
failed.

  uv run -m xyf_dev.device_session --name 417-rehearsal --wait 1800 --timeout 1800 -- \\
      uv run scripts/device/uninstall_rehearsal.py --loops 2 --json build/rehearsal.json
  uv run -m xyf_dev.sim --uninstall-rehearsal --fresh stock --state build/sim-rehearsal &   # once it listens:
  uv run scripts/device/uninstall_rehearsal.py --sim 127.0.0.1:7341,7342
"""

import argparse
import json
import re
import struct
import sys
import time
from pathlib import Path

from xy_forever import device_client, device_jobs, host_write
from xy_forever import package_store as store
from xy_forever import usb_proto as P
from xyf_dev.build import xyf_build
from xyf_dev.host.host_screen import SCREEN_BYTES, screen_png

MODE = xyf_build.REHEARSAL_MODE[len('xyf-') :]
XYF = '/yaffs2/xy-forever'
SETTINGS = XYF + '/settings.json'
SETUP_DONE = b'{"schema":"xy-forever.onboarding","schema_version":1,"state":"done"}\n'  # converge.hpp
FIRMWARE = XYF + '/firmware'
ENTRY = FIRMWARE + '/opxy-121/manifest.json'
RESTARTING = 'Restarting into '  # the uninstall's last line: "Restarting into OP-XY 1.2.1" or into the previous OS
STOCK = 'OP-XY 1.2.1'
CONTENT_STATE = XYF + '/content-state.json'
MENU_LOG = XYF + '/log/menu.txt'
SKIPPED = 'uninstall: rehearsal: | the stock boot write skipped'  # usb_menu_uninstall.cpp uninstall_rehearsal
POLL_S = 0.25
UNINSTALL_S = 600.0  # the uninstall's bound, its content restore included
SETUP_S = 600.0  # the first start's (it copies the OS into the library)
PHASE_FAILED = device_jobs.PHASES.index('failed')


class Failed(Exception):
    pass


class Rehearsal:
    def __init__(self, opts, out=print):
        self.opts, self.out = opts, out
        self.dev = None
        self.settings = None
        self.default = None

    def connect(self):
        self.dev, _, text = device_client.connect(self.opts.timeout)
        return P.Hello(text)

    def read(self, path):
        """The file's bytes, None when absent or not answered (still busy after unless_busy's wait)."""
        try:
            code, data = store.unless_busy(self.dev, lambda: self.dev.read_all(path, limit=1 << 20))
        except OSError, TimeoutError:
            return None
        return bytes(data) if not code else None

    def until(self, what, test, seconds):
        start = time.monotonic()
        while not test():
            if time.monotonic() - start > seconds:
                raise Failed('%s: not within %d s' % (what, seconds))
            device_client.pause(POLL_S)
        return round(time.monotonic() - start, 1)

    def preflight(self):
        hello = self.connect()
        mode = hello.keys.get('mode')
        if mode != MODE:  # the product's uninstall writes stock 1.2.1 to the boot partition: never here
            raise Failed('the device runs mode=%s, not the rehearsal build (mode=%s): not started' % (mode, MODE))
        code, job = device_jobs.job_status(self.dev)
        if not code and 0 < job['phase'] < device_jobs.DONE:
            raise Failed('a job is running (%s): not started' % job['detail'])
        if self.read(XYF + '/onboarding.json') != SETUP_DONE:
            raise Failed('the first start has not ended: not started')
        return hello

    def screen(self, name):
        """The screen as a PNG in --screens (best effort: the device may be restarting)."""
        raw = bytearray()
        try:
            while len(raw) < SCREEN_BYTES:
                code, body = self.dev.call(P.SCREEN, struct.pack('<I', len(raw)))
                if code or len(body) < 5:
                    return
                raw += body[4:]
        except OSError, TimeoutError:
            return
        Path(self.opts.screens).mkdir(parents=True, exist_ok=True)
        (Path(self.opts.screens) / (re.sub(r'[^a-z0-9]+', '-', name.lower()) + '.png')).write_bytes(
            screen_png(bytes(raw[:SCREEN_BYTES]))
        )

    def uninstall(self, n=1):
        """boot.uninstall_start, then job.status until the device goes: [(seconds, stage line)]."""
        code, body = self.dev.call(P.ids.UNINSTALL_START, struct.pack('<I', 1))
        if code:
            raise Failed('uninstall_start: %s' % P.status_name(code))
        job, start, stages = struct.unpack_from('<I', body)[0], time.monotonic(), []
        while time.monotonic() - start < UNINSTALL_S:
            try:
                code, f = device_jobs.job_status(self.dev, job)
            except OSError, TimeoutError:
                break  # the restart
            if code or f is None:
                raise Failed('job.status: %s' % P.status_name(code))
            if not stages or stages[-1][1] != f['detail']:
                stages.append((round(time.monotonic() - start, 1), f['detail']))
                if self.opts.screens:
                    self.screen('loop%d-%02d-%s' % (n, len(stages), f['detail']))
            if f['phase'] == PHASE_FAILED:
                raise Failed('the uninstall failed: %s' % f['detail'])
            device_client.pause(POLL_S)
        else:
            raise Failed('the uninstall did not end within %d s' % UNINSTALL_S)
        if not stages[-1][1].startswith(RESTARTING):
            raise Failed('the device went before the uninstall ended (at "%s")' % stages[-1][1])
        self.dev.t.close()
        return stages

    def checks(self, restored):
        """What the first start put back after the uninstall restored `restored` (its last line's OS): [failures]."""
        failed = []
        # the first start's write window closes after its record says done: busy until then
        code, entries = store.unless_busy(self.dev, lambda: self.dev.list_dir(FIRMWARE))
        library = sorted(name.decode('utf-8', 'replace') for _, _, name in entries) if not code else []
        if restored == STOCK:
            entry = self.read(ENTRY)
            manifest = json.loads(entry) if entry else {}
            if (manifest.get('kind'), manifest.get('version')) != ('official', '1.2.1'):
                failed.append('library: no OS 1.2.1 entry (%s)' % (manifest or 'no manifest'))
        elif 'previous' not in library:
            failed.append('library: no previous entry for %s (%s)' % (restored, library))
        state = device_client.current_state({path: self.read(path) for path in device_client.SLOTS})
        self.default = state[2].get('default') if state else None
        if self.default not in library:
            failed.append('default: %s, not in the library %s' % (self.default, library))
        head = (self.read(CONTENT_STATE) or b'').split(b'\n', 1)[0]
        official = not head or b'"state":"official"' in head
        installed = b'"state":"installed"' in head and b'"entry":"%s"' % (self.default or '').encode() in head
        if not (official if self.default == 'opxy-121' else installed):
            failed.append('content for %s: %s' % (self.default, head.decode('utf-8', 'replace') or 'official'))
        try:  # the menu log's first write carries the rehearsal's boot
            self.until('menu log', lambda: SKIPPED in (self.read(MENU_LOG) or b'').decode('utf-8', 'replace'), 30)
        except Failed:
            failed.append('menu log: no "%s" line' % SKIPPED)
        return failed

    def put_back_settings(self):
        if self.settings is None:
            return
        code = store.unless_busy(
            self.dev, lambda: (host_write.put(self.dev, self.settings, SETTINGS, say=lambda _: None),)
        )[0]
        if code:
            raise Failed('settings.json not written back: %s' % P.status_name(code))

    def loop(self, n):
        start = time.monotonic()
        stages = self.uninstall(n)
        self.connect()  # a boot that runs the first start allows its computer without asking
        setup = self.until('the first start', lambda: self.read(XYF + '/onboarding.json') == SETUP_DONE, SETUP_S)
        restored = stages[-1][1][len(RESTARTING) :]
        failed = self.checks(restored)
        self.put_back_settings()
        row = dict(
            loop=n,
            passed=not failed,
            seconds=round(time.monotonic() - start, 1),
            uninstall_s=stages[-1][0],
            first_start_s=setup,
            restored=restored,
            default=self.default,
            stages=stages,
            failed=failed,
        )
        self.out(
            'loop %d: %s in %.1f s (uninstall %.1f s, %d stage lines; first start %.1f s; default %s)%s'
            % (
                n,
                'passed' if not failed else 'FAILED',
                row['seconds'],
                row['uninstall_s'],
                len(stages),
                setup,
                self.default,
                ''.join('\n  ' + f for f in failed),
            )
        )
        return row

    def run(self, loops):
        hello = self.preflight()
        self.out('device: %s' % hello.describe())
        self.settings = self.read(SETTINGS)
        rows = []
        for n in range(1, loops + 1):
            try:
                rows.append(self.loop(n))
            except Failed as error:
                rows.append(dict(loop=n, passed=False, failed=[str(error)]))
                self.out('loop %d: FAILED: %s' % (n, error))
            if not rows[-1]['passed']:
                break
        return rows


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--sim', metavar='HOST:PORT,CONTROL', help='the device simulator instead of the USB port')
    parser.add_argument('--loops', type=int, default=1, help='uninstall and first start this often (default 1)')
    parser.add_argument('--json', help='write the results here')
    parser.add_argument('--screens', metavar='DIR', help='keep the screen at each new stage line here (PNG)')
    parser.add_argument('--timeout', type=float, default=120.0, help='connecting, after the restart too')
    opts = parser.parse_args(argv)
    if opts.sim:
        device_client.SIM = opts.sim
    try:
        rows = Rehearsal(opts).run(opts.loops)
    except Failed as error:
        print('uninstall_rehearsal: %s' % error, file=sys.stderr)
        return 1
    if opts.json:
        with open(opts.json, 'w') as f:
            json.dump(dict(loops=rows), f, indent=1)
    return 0 if all(r['passed'] for r in rows) else 1


if __name__ == '__main__':
    sys.exit(main())
