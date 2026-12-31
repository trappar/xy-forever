"""A answers a row of stats of blobs from its own table (target/link/blob_table.hpp) instead of yaffs's walk along the
folder. The simulator ends A if such an answer is another file than the request names, or uses an object yaffs no
longer has (host/sim/stock_find.ipp); object_stats counts them. The table itself:
tests/native/blob_table_test.cpp; in a whole switch: test_sim_firmware_import.py."""

import hashlib
import unittest

import pytest
import test_simulator as S

QUERY_CLASS, STAT = 0x11907388, 0x22
LOAD = 0x424C4D52  # file_engine.hpp load_blobs
ADOPT = 0x014D4205  # managed_blob_link.hpp: version, tag, adopt
RENAME_FROM, RENAME_TO = 0x52464E52, 0x4F544E52  # file_engine.hpp
BLOBS, LOG = '/yaffs2/xy-forever/blobs/', '/yaffs2/xy-forever/log/'
FOUND, MISSING = (0, 0), (-1, 2)
WORTH = 8  # stats in a row before A reads the folder (storage_server_blobs.ipp blobs_worth)


def name_sum(name):
    """yaffs's 16-bit sum of a name."""
    return sum((i + 1) * (ord(c) & 0x1F) for i, c in enumerate(name)) & 0xFFFF


def names(count):
    """count blob names, the last two with the same sum."""
    out = [hashlib.sha256(b'%d' % i).hexdigest() for i in range(count - 2)]
    seen = {}
    for i in range(count, 100000):
        name = hashlib.sha256(b'%d' % i).hexdigest()
        if name_sum(name) in seen:
            return [*out, seen[name_sum(name)], name]
        seen[name_sum(name)] = name
    raise AssertionError('no two names with the same sum')


@unittest.skipIf(S.UNAVAILABLE, S.UNAVAILABLE)
class BlobStats(unittest.TestCase):
    setUpClass = classmethod(S.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(S.SimulatorTest.tearDownClass.__func__)
    setUp = S.SimulatorTest.setUp
    tearDown = S.SimulatorTest.tearDown
    connect = S.SimulatorTest.connect
    a_request = S.SimulatorTest.a_request
    command = S.SimulatorTest.command
    write_entry = S.SimulatorTest.write_entry

    def stat(self, name):
        return self.a_request(QUERY_CLASS, STAT, path=BLOBS + name)

    def load(self):
        """The names yaffs has not loaded since the mount, loaded (as the idle menu asks: a search stops at one)."""
        for _ in range(100):
            more, error = self.a_request(S.PATH_CLASS, 0x21, LOAD, path=BLOBS[:-1])
            self.assertIn((more, error), ((0, 0), (1, 0)))
            if not more:
                return
        self.fail('it does not end')

    def look(self, there, gone=()):
        """A row of stats, each answered as the folder is; how many the table answered."""
        before = self.sim.status()['object_stats']
        for name in there:
            self.assertEqual(self.stat(name), FOUND, name)
        for name in gone:
            self.assertEqual(self.stat(name), MISSING, name)
        return self.sim.status()['object_stats'] - before

    @pytest.mark.sim
    def test_every_change_between_two_looks(self):
        """Kept: A's table of blobs never answers for a file that was removed, renamed, added again or mounted again."""
        folder = self.dir / 'yaffs2/xy-forever/blobs'
        folder.mkdir(parents=True, exist_ok=True)
        every = names(16)
        for name in every:
            (folder / name).write_bytes(name.encode())
        for made in 'upgrade', 'xy-forever/log', 'xy-forever/tmp/pkg-1':
            (self.dir / 'yaffs2' / made).mkdir(parents=True, exist_ok=True)
        (self.dir / 'yaffs2/xy-forever/tmp/pkg-1/m').write_bytes(b'member')
        (self.dir / 'yaffs2/xy-forever/tmp/pkg-1/m').chmod(0o444)
        (self.dir / 'yaffs2/xy-forever/log/link').symlink_to('../../upgrade/x.tfw')
        self.connect(startup_ready=True)
        self.write_entry()
        full = len(every) - (WORTH - 1)
        self.load()
        loads = self.sim.status()['blob_loads']
        self.load()
        self.assertEqual(self.sim.status()['blob_loads'], loads)  # each once
        self.assertEqual(self.look(every), full)
        self.assertEqual(self.look(every, ['0' * 64]), len(every))  # the table stays; a missing name asks yaffs

        first, last = every[0], every[-1]
        self.assertEqual(self.a_request(S.PATH_CLASS, 0x25, path=BLOBS + first), (0, 0))  # removed
        self.assertEqual(self.look(every[1:], [first]), full - 1)
        self.assertEqual(self.a_request(S.PATH_CLASS, 0x21, RENAME_FROM, path=BLOBS + last), (0, 0))
        self.assertEqual(self.a_request(S.PATH_CLASS, 0x21, RENAME_TO, path=BLOBS + first), (0, 0))  # renamed
        self.assertEqual(self.look(every[:-1], [last]), full - 1)
        fd, error = self.a_request(S.PATH_CLASS, 0x29, 0x8301, path=BLOBS + last)  # added again, in freed memory
        self.assertGreaterEqual(fd, 0, error)
        self.assertEqual(self.a_request(S.PARTITION_CLASS, 0x2D, fd), (0, 0))
        self.assertEqual(self.look(every), full)

        # An import's file becomes a blob, and gets its link, in one request that is none of the engine's.
        frame = '/yaffs2/xy-forever/tmp/pkg-1/m\x01' + '1' * 64
        self.assertEqual(self.a_request(S.PATH_CLASS, 0x21, ADOPT, path=frame), (0, 0))
        every.append('1' * 64)
        full += 1
        self.assertEqual(self.look(every), full)

        # A refused change mounts blobs/ again and is not itself a change: only the count of mounts drops the table.
        self.assertEqual(self.a_request(S.PARTITION_CLASS, 9), (3, 0))
        self.assertTrue(self.command(S.FILE_WRITE_ITEM))  # the write entry, its window not open yet
        self.assertEqual(self.a_request(S.PARTITION_CLASS, 8), (0, 0))
        self.load()
        self.assertEqual(self.look(every), full)
        mounts = self.sim.status()['rw_mounts']
        self.sim.set('fail_mount', 2)  # the window opens by an unmount and a mount instead of a change in place
        self.assertEqual(self.a_request(S.PATH_CLASS, 0x29, 0x8301, path=LOG + 'link'), (-1, S.EACCES))
        self.sim.set('fail_mount', 0)
        self.assertGreater(self.sim.status()['rw_mounts'], mounts)
        self.load()
        self.assertEqual(self.look(every), full)


if __name__ == '__main__':
    unittest.main()
