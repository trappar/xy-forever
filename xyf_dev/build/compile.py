"""Run the authenticated Blackfin toolchain (xyf_dev/build/toolchain.py)."""

import concurrent.futures
import os
import re
import subprocess
from pathlib import Path

from xy_forever.common import sha256_hex

from .toolchain import CXX_FLAGS, authenticate

SOURCE = Path(__file__).resolve().parents[2]

# What -Os leaves larger than it could be: registers kept for what a loop could compute again, one-time functions copied
# into their caller, and registers saved around calls.
SMALLER = ('-fno-move-loop-invariants', '-fno-tree-loop-im', '-fno-inline-functions-called-once', '-fno-caller-saves')
# The units that go without, as their loops take time that shows: drawing (frame.cpp unpacks the font and shapes too),
# every byte of a file or an image (sums, ciphers, inflating, copies, text), and transfers (USB, the link, storage).
TIMED_UNITS = frozenset(
    (
        *('gfx', 'frame', 'key_ui'),
        *('crc32', 'hash', 'aes', 'p224', 'packet_engine', 'inflate', 'zip', 'tfw', 'ldr', 'memory', 'copy', 'text'),
        *('usb_proto', 'usb_menu_transport', 'usb_menu_stream', 'usb_menu_files', 'usb_menu_file_write'),
        *('mtp_usb', 'mtp_usb_stock', 'mtp_session', 'mtp_responder'),
        *('peer_boot', 'peer_services', 'file_client', 'file_engine', 'storage_server', 'fat_volume'),
    )
)


def size_flags(name):
    return () if name in TIMED_UNITS else SMALLER


def sha(data):
    return sha256_hex(data)


def toolchain():
    return authenticate()


def invoke(argv, commands):
    argv = list(map(str, argv))
    commands.append(argv)
    result = subprocess.run(argv, cwd=SOURCE, text=True, capture_output=True)
    if result.returncode:
        raise RuntimeError(f'Command failed: {argv}\n{result.stdout}\n{result.stderr}')
    if '-S' in argv:  # compiled, not yet assembled
        made = Path(argv[argv.index('-o') + 1])
        made.write_text(align_functions(made.read_text()))
    return result.stdout


# The start of a compiled function: its own section, the alignment, then its name.
FUNCTION = re.compile(
    r'(\t\.section\t\.text\.(?!entry,)[^\n]*\n\t\.align )4(\n(?:\s*\.(?:global|weak)\s[^\n]*\n)?\.type \S+, STT_FUNC;\n)'
)


def align_functions(text):
    """A unit's assembly with its functions at 2 bytes, as Blackfin needs. GCC puts them at 4 (FUNCTION_BOUNDARY) and has
    no switch for less. Nothing else changes: data, strings, jump tables, alignment inside a function, .text.entry and
    toplevel assembly. The hand-written .s files never come here."""
    return FUNCTION.sub(r'\g<1>2\2', text)


def compile_core(out, compiler, tools, commands, names=('ldr',), subdirectory='native'):
    flags = [f for f in CXX_FLAGS if f != '-O2'] + ['-Os', '-fstack-usage']
    for name in names:
        invoke(
            [
                compiler['cxx'],
                *flags,
                *size_flags(name),
                '-S',
                SOURCE / subdirectory / (name + '.cpp'),
                '-o',
                out / (name + '.s'),
            ],
            commands,
        )
        invoke([tools['as'], '-mcpu=bf707', '-o', out / (name + '.o'), out / (name + '.s')], commands)
        (out / (name + '.asm')).write_text(invoke([tools['objdump'], '-dr', out / (name + '.o')], commands))
    return flags


class Jobs:
    """A build's compiles and links. The compiles run side by side (commands keeps their order); every link first
    waits for them all. A file compiled again (other defines) first waits for the earlier compile of it."""

    def __init__(self, out, compiler, tools, commands, flags):
        self.out, self.compiler, self.tools, self.commands, self.flags = out, compiler, tools, commands, flags
        self.pool, self.pending, self.outputs = concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4), [], set()

    def cpp(self, name, path, defines=()):
        out, tools = self.out, self.tools
        self.submit(
            [
                self.compiler['cxx'],
                *self.flags,
                *size_flags(name),
                *defines,
                '-I',
                SOURCE / 'target',
                '-S',
                path,
                '-o',
                out / (name + '.s'),
            ],
            [tools['as'], '-mcpu=bf707', '-o', out / (name + '.o'), out / (name + '.s')],
        )

    def assembly(self, name, path):
        self.submit([self.tools['as'], '-mcpu=bf707', '-o', self.out / (name + '.o'), path])

    def submit(self, *argvs):
        made = {str(argv[argv.index('-o') + 1]) for argv in argvs}
        if made & self.outputs:
            self.compiled()
        self.outputs.update(made)
        for argv in argvs:
            self.commands.append(list(map(str, argv)))
        self.pending.append(self.pool.submit(lambda: [invoke(argv, []) for argv in argvs]))

    def compiled(self):
        while self.pending:
            self.pending.pop(0).result()  # the first failure raises here
        self.outputs.clear()

    def invoke(self, argv):
        return invoke(argv, self.commands)

    def link(self, stem, base, limit, entry, names, boot_zero=None):
        self.compiled()
        out, tools = self.out, self.tools
        script = out / (stem + '.ld')
        # Keep the zero initializers in the ELF so verify_elf can prove that clearing exactly this
        # range on entry reproduces them. Only the flat module excludes these bytes.
        zero = (
            ' .boot_zero '
            + hex(boot_zero[0])
            + ' : ALIGN(32) { __boot_zero_start = .; *(.boot_zero) . = ALIGN(4); __boot_zero_end = .; }\n'
            if boot_zero is not None
            else ''
        )
        heads = ' __boot_heads_start = .; KEEP(*(.boot_heads)) __boot_heads_end = .;' if boot_zero is not None else ''
        zero_assert = (
            'ASSERT(__boot_zero_end <= ' + hex(boot_zero[1]) + ', "Boot zero exceeds reservation")\n'
            if boot_zero is not None
            else ''
        )
        script.write_text(
            'OUTPUT_FORMAT("elf32-bfin")\nENTRY(' + entry + ')\nSECTIONS {\n'
            ' . = ' + hex(base) + ';\n'
            ' .text : { KEEP(*(.text.entry)) *(.text*) }\n'
            ' .rodata : ALIGN(4) { *(.rodata*) *(.data.rel.ro*)' + heads + ' }\n'
            ' .data : ALIGN(4) { *(.data*) *(.sdata*) }\n'
            ' .bss (NOLOAD) : ALIGN(4) { *(.bss*) *(.sbss*) *(COMMON) }\n'
            ' __end = .;\n' + zero + ' /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }\n}\n'
            'ASSERT(SIZEOF(.bss) == 0, "No implicit BSS")\n'
            'ASSERT(__end <= ' + hex(limit) + ', "Module exceeds reservation")\n' + zero_assert
        )
        gc = ['--gc-sections'] if stem in ('module', 'stage2') else []
        self.invoke(
            [
                tools['ld'],
                '--no-undefined',
                *gc,
                '-T',
                script,
                '-Map',
                out / (stem + '.map'),
                '-o',
                out / (stem + '.elf'),
                *[out / (n + '.o') for n in names],
            ]
        )
        omit = ['-R', '.boot_zero'] if boot_zero is not None else []
        self.invoke([tools['objcopy'], *omit, '-O', 'binary', out / (stem + '.elf'), out / (stem + '.bin')])
        (out / (stem + '.asm')).write_text(self.invoke([tools['objdump'], '-d', out / (stem + '.elf')]))

    def shutdown(self):
        self.pool.shutdown()
