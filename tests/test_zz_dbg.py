import struct

import test_sim_pack_import as I

from xy_forever import xyf_host as host
from xy_forever.usb_proto import ids


class D(I.PackImport):
    def test_dbg(self):
        self.sim.set('rename_fault_kind', 2)
        self.sim.set('rename_fault', 1)
        before = self.sim.status()['cuts']
        self.assertEqual(self.start()[0], ids.S_OK)
        self.wait(lambda state: state['cuts'] == before + 1 and state['listening'], what='cut')
        dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.links.append(dev)
        print('hello', dev.hello()[0])
        for k in range(6):
            space = dev.call(ids.STORAGE_SPACE, struct.pack('<I', 1))[0]
            lst = dev.list_dir('/yaffs2/xy-forever')[0]
            s = self.sim.status()
            print(
                k,
                'space',
                space,
                'list',
                lst,
                'rw',
                s['rw_open'],
                'ops',
                s['storage_ops'],
                sorted(p.name for p in (self.root / 'xy-forever/tmp').iterdir()),
            )
        log = self.sim.log.read_text(errors='replace').splitlines()
        i = max(k for k, l in enumerate(log) if 'power cut' in l)
        print('\n'.join(log[i : i + 40]))


for n in list(vars(I.PackImport)):
    if n.startswith('test_'):
        setattr(D, n, None)
