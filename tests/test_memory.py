"""native/memory.cpp, the device's memcpy, memset, memmove and memcmp: the same results as the host libc's on random
buffers (host/test/memory_main.cpp, the file compiled alone with its symbols renamed). The simulator links libc's."""

import subprocess
import unittest

import xyf_hosttest


class DeviceMemoryTest(unittest.TestCase):
    def test_routines_agree_with_libc(self):
        run = subprocess.run([str(xyf_hosttest.program('memory_check'))], capture_output=True, text=True)
        self.assertEqual(run.stdout, 'ok\n')
