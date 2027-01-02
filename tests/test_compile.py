"""How the build makes the compiled units small (xyf_dev/build/compile.py)."""

import unittest

from xyf_dev.build.compile import TIMED_UNITS, align_functions
from xyf_dev.build.xyf_build import MODULE_OBJECTS


def function(section, bind='.global _f;\n'):
    return '\t.section\t%s\n\t.align 4\n%s.type _f, STT_FUNC;\n_f:\n\trts;\n' % (section, bind)


class AlignFunctions(unittest.TestCase):
    def test_functions_start_at_two_bytes(self):
        for text in (
            function('.text._f,"ax",@progbits'),
            function('.text._f,"ax",@progbits', ''),  # static
            function('.text._f,"axG",@progbits,_f,comdat', '\t.weak\t_f\n'),
            function('.text.unlikely._f,"ax",@progbits'),
        ):
            self.assertEqual(align_functions(text), text.replace('.align 4', '.align 2'))
            self.assertEqual(align_functions(text * 2), text.replace('.align 4', '.align 2') * 2)

    def test_everything_else_stays(self):
        for text in (
            '\t.section\t.rodata._f.str1.4,"aMS",@progbits,1\n\t.align 4\n.LC0:\n\t.string\t"one"\n',
            '\t.section\t.rodata._ZL5table,"a",@progbits\n\t.align 4\n\t.type\t_t, @object\n_t:\n\t.long\t1\n',
            '\t.section\t.rodata\n\t.align 4\n.L5:\n\t.long\t.L3\n',  # a jump table
            '\t.section\t.boot_heads,"a",@progbits\n\t.align 4\n_h:\n\t.long\t1\n',
            function('.text.entry,"ax",@progbits'),
            '.text\n.align 2\n.global _v\n.type _v, STT_FUNC\n_v:\n\tRTX;\n',  # toplevel assembly
            '\t.section\t.text._f,"ax",@progbits\n\t.align 4\n.L9:\n\t.long\t1\n',
            '\t.section\t.text._f,"ax",@progbits\n_f:\n\tNOP;\n\t.p2align 3\n\t.align 4\n.type _g, STT_FUNC;\n_g:\n',
        ):
            self.assertEqual(align_functions(text), text)


class TimedUnits(unittest.TestCase):
    def test_every_name_is_a_unit(self):
        self.assertEqual(TIMED_UNITS - set(MODULE_OBJECTS), set())
