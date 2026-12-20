#!/usr/bin/env python3
"""#513: read the stock OS's /fat32 volume sector by sector, read-only, through #7's diagnostic (user_sector).

A reads each sector with the stock sector executor (the bootloader's single-sector eMMC read), only inside the
/fat32 region (native/fat_region.hpp); nothing is written. Reads the boot sector, FSINFO and the backup boot
sector, then walks the root folder and /projects through the FAT and lists them. Results and the raw sectors stay
under the private folder. On a lost answer stop: no speculative reset. End state: menu with keepalive.
"""

import argparse
import json
import struct
import sys
import time
from datetime import datetime
from pathlib import Path

import boot_probe as B
from device_pass import Keepalive

from xy_forever import paths
from xy_forever import xyf_host as host

USER_SECTOR = 4
SPLIT, OFFSET, FIRST, END = 0xCF8000, 0x1000000, 0xCF8000, 0x1CF8000  # native/fat_region.hpp
MAX_READS = 400


def physical(logical):
    return logical + OFFSET if logical < SPLIT else logical


class Volume:
    def __init__(self, dev, folder):
        self.dev, self.folder, self.reads, self.cache = dev, folder, 0, {}

    def sector(self, logical):
        if logical in self.cache:
            return self.cache[logical]
        at = physical(logical)
        if not FIRST <= at < END:
            raise B.ProbeError('sector %#x outside the /fat32 region' % at)
        if self.reads >= MAX_READS:
            raise B.ProbeError('read budget spent')
        self.reads += 1
        data = B.call(self.dev, USER_SECTOR, at)
        if len(data) != 512:
            raise B.ProbeError('short sector %#x' % at)
        (self.folder / ('sector-%07x.bin' % at)).write_bytes(data)
        self.cache[logical] = data
        return data


def boot_record(data):
    names = (
        'bytes_per_sector sectors_per_cluster reserved fats root_entries total16 media fat16 '
        'per_track heads hidden total32 fat32 flags version root_cluster fsinfo backup'
    ).split()
    values = struct.unpack_from('<HBHBHHBHHHIIIHHIHH', data, 11)
    record = dict(zip(names, values))
    record.update(
        jump=data[:3].hex(),
        oem=data[3:11].decode('latin-1'),
        signature=data[510:512].hex(),
        label=data[71:82].decode('latin-1'),
        type=data[82:90].decode('latin-1'),
    )
    return record


def entries(data):
    """(name, attributes, first cluster, size) of each live entry, long names joined."""
    out, long_parts = [], []
    for i in range(0, len(data), 32):
        e = data[i : i + 32]
        if e[0] == 0:
            return out, True
        if e[0] == 0xE5:
            long_parts = []
            continue
        attributes = e[11]
        if attributes == 0x0F:
            long_parts.insert(0, e[1:11] + e[14:26] + e[28:32])
            continue
        if long_parts:
            name = b''.join(long_parts).decode('utf-16-le', 'replace').split('\0')[0]
        else:
            base, ext = e[:8].decode('latin-1').rstrip(), e[8:11].decode('latin-1').rstrip()
            name = base + ('.' + ext if ext else '')
        long_parts = []
        cluster = struct.unpack_from('<H', e, 20)[0] << 16 | struct.unpack_from('<H', e, 26)[0]
        out.append((name, attributes, cluster, struct.unpack_from('<I', e, 28)[0]))
    return out, False


def run(dev, folder):
    result = dict(format='xyf-fat-probe/1', restored=False)
    opened, lost = False, False
    try:
        deadline = time.monotonic() + 10
        while True:
            try:
                B.call(dev, B.BEGIN)
                opened = True
                break
            except B.ProbeError as error:
                if 'busy' not in str(error) or time.monotonic() >= deadline:
                    raise
                time.sleep(0.1)
        v = Volume(dev, folder)
        first = v.sector(0)
        base = 0
        if first[510:512] == b'\x55\xaa' and first[0x1C2] in (0x0B, 0x0C) and first[82:90] != b'FAT32   ':
            # an MBR: partition 1 (status, CHS, type, CHS, first sector, sectors)
            status, kind, base, count = first[0x1BE], first[0x1C2], *struct.unpack_from('<II', first, 0x1C6)
            result['mbr'] = dict(status=status, type=kind, first_sector=base, sectors=count)
        boot = v.sector(base)
        record = result['boot'] = boot_record(boot)
        if record['signature'] != '55aa' or record['type'] != 'FAT32   ' or record['bytes_per_sector'] != 512:
            raise B.ProbeError('no FAT32 boot sector at logical %#x' % base)
        fsinfo = v.sector(base + record['fsinfo'])
        result['fsinfo'] = dict(
            lead='%08x' % struct.unpack_from('<I', fsinfo, 0)[0],
            struct='%08x' % struct.unpack_from('<I', fsinfo, 484)[0],
            free_clusters=struct.unpack_from('<I', fsinfo, 488)[0],
            next_free=struct.unpack_from('<I', fsinfo, 492)[0],
            trail='%08x' % struct.unpack_from('<I', fsinfo, 508)[0],
        )
        result['backup_boot_matches'] = v.sector(base + record['backup']) == boot if record['backup'] else None
        fat_start = base + record['reserved']
        data_start = fat_start + record['fats'] * record['fat32']
        spc = record['sectors_per_cluster']
        result['layout'] = dict(
            fat_start=fat_start,
            data_start=data_start,
            clusters=(record['total32'] - (data_start - base)) // spc,
            volume_sectors=record['total32'],
            fits_region=base + record['total32'] <= OFFSET,
        )

        def chain(cluster, limit=64):
            out = []
            while 2 <= cluster < 0x0FFFFFF7 and len(out) < limit:
                out.append(cluster)
                at = cluster * 4
                fat = v.sector(fat_start + at // 512)
                cluster = struct.unpack_from('<I', fat, at % 512)[0] & 0x0FFFFFFF
            return out

        def listing(cluster, max_clusters=4):
            found = []
            for c in chain(cluster, max_clusters):
                for s in range(spc):
                    got, done = entries(v.sector(data_start + (c - 2) * spc + s))
                    found += got
                    if done:
                        return found
            return found

        def show(items):
            return [dict(name=n, folder=bool(a & 0x10), cluster=c, size=s) for n, a, c, s in items if not a & 0x08]

        root = listing(record['root_cluster'])
        result['root'] = show(root)
        projects = next((x for x in root if x[0].lower() == 'projects' and x[1] & 0x10), None)
        if projects:
            inside = listing(projects[2])
            result['projects'] = show(inside)
            result['workspace_xy'] = next((show([x])[0] for x in inside if x[0].lower() == 'workspace.xy'), None)
        result['reads'] = v.reads
    except (ConnectionError, TimeoutError) as error:
        lost = True
        result['link_lost'] = True
        result['error'] = '%s; power cycle needed if the service no longer answers' % error
    except (B.ProbeError, OSError) as error:
        result['error'] = str(error)
    finally:
        if opened and not lost:
            try:
                B.call(dev, B.END)
                result['restored'] = True
            except (B.ProbeError, OSError, TimeoutError) as error:
                result['restore_error'] = str(error)
                if isinstance(error, (OSError, TimeoutError)):
                    result['link_lost'] = True
        (folder / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args(argv)
    folder = args.out or paths.SESSIONS / (datetime.now().strftime('%Y-%m-%d-%H%M%S') + '-fat-probe')
    folder = paths.private_output(folder)
    keep = Keepalive()
    keep.stop_running()
    time.sleep(2)
    try:
        dev, _, _ = host.connect(5)
    except SystemExit:
        print('NEED: power on holding PLAY')
        return 3
    result = None
    try:
        folder.mkdir(parents=True, exist_ok=False)
        result = run(dev, folder)
        print(json.dumps(result, indent=2))
        print('folder:', folder)
        return 0 if result['restored'] and 'error' not in result else 1
    finally:
        dev.t.close()
        if result is not None and not result.get('link_lost'):
            pid = keep.start(folder)
            if pid is not None:
                print('keepalive pid', pid)


if __name__ == '__main__':
    sys.exit(main())
