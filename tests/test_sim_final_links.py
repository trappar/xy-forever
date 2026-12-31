"""A refuses a writable open whose final link reaches an inbox file (issue #6: final_link_reaches_inbox, the one
caller of the stock lookup 889fa2be). Simulator only: host links stand for yaffs links (absolute ones by their host
path), so yaffs hardlinks are not modelled here."""

import hashlib
import unittest

import pytest
import test_simulator as S

WRITE = 0x8301  # the stock "wb" open flags
LOG = '/yaffs2/xy-forever/log/'
LINK_REQUEST = 1 << 24 | 0x4D4200  # managed_blob_link: version, tag; its operation in the low byte


@unittest.skipIf(S.UNAVAILABLE, S.UNAVAILABLE)
class FinalLinks(unittest.TestCase):
    setUpClass = classmethod(S.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(S.SimulatorTest.tearDownClass.__func__)
    setUp = S.SimulatorTest.setUp
    tearDown = S.SimulatorTest.tearDown
    connect = S.SimulatorTest.connect
    write = S.SimulatorTest.write
    a_request = S.SimulatorTest.a_request
    command = S.SimulatorTest.command
    write_entry = S.SimulatorTest.write_entry

    def seed(self, entry=True):
        root = self.dir / 'yaffs2'
        log = root / 'xy-forever/log'
        (root / 'upgrade/sub').mkdir(parents=True)
        (root / 'upgrade/sub/x.tfw').write_bytes(b'unchanged')
        (root / 'user').mkdir()
        (root / 'user/song.bin').write_bytes(b'mine')
        (log / 'rel').symlink_to('../../upgrade/sub/x.tfw')  # relative, from the link's folder
        (log / 'abs').symlink_to(root / 'upgrade/sub/x.tfw')  # absolute (/yaffs2/upgrade/sub/x.tfw)
        (log / 'chain').symlink_to('rel')  # relative -> relative
        (root / 'user/hop').symlink_to(root / 'xy-forever/log/rel')  # absolute -> relative
        (log / 'chain-abs').symlink_to(root / 'user/hop')
        (log / 'missing').symlink_to('../../upgrade/sub/new.tfw')  # a missing target in the inbox
        (log / 'dangling').symlink_to('../../user/new.bin')  # a missing target outside it
        (log / 'song').symlink_to('../../user/song.bin')  # benign
        (log / 'loop-a').symlink_to('loop-b')
        (log / 'loop-b').symlink_to('loop-a')
        (log / 'long').symlink_to('long-1')  # 7 links, then the inbox file
        for i in range(1, 7):
            (log / ('long-%d' % i)).symlink_to('long-%d' % (i + 1) if i < 6 else 'rel')
        for n in (6, 7):  # n links, then an ordinary file
            for i in range(n):
                (log / ('to-song-%d-%d' % (n, i))).symlink_to(
                    'to-song-%d-%d' % (n, i + 1) if i < n - 1 else '../../user/song.bin'
                )
        self.connect(startup_ready=True)
        if entry:
            self.write_entry()
        return root

    def open_close(self, path, flags=WRITE):
        fd, error = self.a_request(S.PATH_CLASS, 0x29, flags, path=path)
        if fd >= 0:
            self.assertEqual(self.a_request(S.PARTITION_CLASS, 0x2D, fd), (0, 0))
        return fd, error

    @pytest.mark.sim
    def test_writable_opens_through_final_links_to_the_inbox_are_refused(self):
        """Kept: Protected paths: writable opens through links to the inbox are refused, and so are an
        import's files through folder links."""
        root = self.seed()
        for name in ('rel', 'abs', 'chain', 'chain-abs', 'missing', 'loop-a', 'long'):
            self.assertEqual(self.open_close(LOG + name), (-1, S.EACCES), name)
        self.assertEqual((root / 'upgrade/sub/x.tfw').read_bytes(), b'unchanged')
        self.assertEqual(sorted(p.name for p in (root / 'upgrade/sub').iterdir()), ['x.tfw'])
        fd, error = self.open_close(LOG + 'chain-abs', 0)  # reading through them: as before
        self.assertEqual(error, 0)
        self.assertGreaterEqual(fd, 0)
        self.imports_files_stay_outside(root)

    @pytest.mark.sim
    def test_staged_write_through_a_final_link_is_refused(self):
        """Kept: Protected paths: a staged write through a link is refused. The original reproduction: file.write_staged onto a log name that links to an inbox file."""
        root = self.seed(entry=False)
        dev = self.links[-1]
        for name in ('rel', 'abs', 'chain-abs'):
            self.assertEqual(self.write(dev, b'replaced', LOG + name)[0], S.ids.S_STORAGE, name)  # A's EACCES
        self.assertEqual((root / 'upgrade/sub/x.tfw').read_bytes(), b'unchanged')
        self.assertEqual(self.write(dev, b'new song', LOG + 'song')[0], 0)
        self.assertEqual((root / 'user/song.bin').read_bytes(), b'new song')

    def managed(self, op, name, digest=''):
        """managed_blob_link's create (3), close (2) and adopt (5) as B sends them: A's status."""
        path = '/yaffs2/xy-forever/tmp/' + name
        return self.a_request(S.PATH_CLASS, 0x21, LINK_REQUEST | op, path=path + ('\x01' + digest if digest else ''))[0]

    @pytest.mark.sim
    def test_a_local_copy_writes_only_new_scratch_and_always_answers(self):
        """Kept: A must return the whole page even on refusal. An interrupted copy closes both files."""
        root = self.seed()
        tmp = root / 'xy-forever/tmp'
        tmp.mkdir(exist_ok=True)
        source = tmp / 'source'
        data = bytes(range(256)) * 65
        source.write_bytes(data)

        def page(handle=LINK_REQUEST | 8):
            tag = self.sim.inject(S.SECTOR_CLASS, 0x2F, handle, 0x434F5059)
            reply = self.sim.until(lambda: self.sim.injected(tag)['done'] and self.sim.injected(tag), 'copy answer')
            self.assertEqual(reply['body'], 16384)
            return reply['result'], reply['error']

        self.assertEqual(page(), (-1, S.ids.S_BUSY))
        self.assertNotEqual(self.managed(6, 'source'), 0)  # exclusive, even for ordinary files
        (tmp / 'bad').symlink_to(root / 'upgrade/sub')
        self.assertEqual(self.managed(6, 'bad/a'), S.ids.S_REFUSED)
        self.assertEqual(self.managed(6, 'copy'), 0)
        self.assertNotEqual(self.managed(7, '../source'), 0)
        self.assertEqual(self.managed(7, 'source'), 0)
        self.assertEqual(page(LINK_REQUEST | 8 | (2 << 24)), (-1, S.ids.S_UNSUPPORTED))
        self.assertEqual(page(), (16384, 0))
        self.assertEqual(self.a_request(S.PARTITION_CLASS, 9)[0], 3)
        self.assertEqual((tmp / 'copy').read_bytes(), data[:16384])
        self.assertEqual(source.read_bytes(), data)
        self.assertFalse((root / 'upgrade/sub/a').exists())
        self.assertEqual(page(), (-1, S.ids.S_BUSY))

    def imports_files_stay_outside(self, root):
        """A pack's file is not created in the inbox, or moved into blobs/, through a folder link on either side: ours
        into the inbox, or the inbox into ours."""
        ours = root / 'xy-forever'
        for name in ('tmp/pkg-a/samples', 'blobs'):
            (ours / name).mkdir(parents=True, exist_ok=True)
        digest = hashlib.sha256(b'').hexdigest()
        samples, upgrade = ours / 'tmp/pkg-a/samples', root / 'upgrade'

        def unpack(name):
            """A's answers to create, and to adopt of a closed file at that name (put there by the test if refused)."""
            made = self.managed(3, name)
            if made == 0:
                self.assertEqual(self.managed(2, name), 0)
            else:
                (ours / 'tmp' / name).touch(0o444)
            return made, self.managed(5, name, digest)

        self.assertEqual(unpack('pkg-a/samples/a.wav'), (0, 0))
        self.assertTrue((samples / 'a.wav').samefile(ours / 'blobs' / digest))
        (ours / 'blobs' / digest).unlink()
        # our folder leads into the inbox
        samples.rename(ours / 'tmp/kept')
        samples.symlink_to(upgrade / 'sub')
        self.assertEqual(unpack('pkg-a/samples/b.wav'), (S.ids.S_REFUSED, S.ids.S_REFUSED))
        self.assertEqual(
            sorted(p.name for p in (upgrade / 'sub').iterdir()), ['b.wav', 'x.tfw']
        )  # the test's own, not moved
        samples.unlink()
        (ours / 'tmp/kept').rename(samples)
        # the inbox leads into ours: every folder on our path is a real one, and it is the inbox all the same
        upgrade.rename(root / 'was')
        for target in (samples, ours / 'blobs'):
            upgrade.symlink_to(target)
            made, adopted = unpack('pkg-a/samples/c.wav')
            self.assertEqual(made, S.ids.S_REFUSED if target == samples else 0)
            self.assertNotEqual(adopted, 0, target)
            self.assertEqual(list((ours / 'blobs').iterdir()), [], target)
            (samples / 'c.wav').unlink()
            upgrade.unlink()
        self.assertEqual(unpack('pkg-a/samples/d.wav'), (0, 0))  # no inbox


if __name__ == '__main__':
    unittest.main()
