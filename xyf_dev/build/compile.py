"""Run the authenticated Blackfin toolchain (xyf_dev/build/toolchain.py)."""

import concurrent.futures
import os
import subprocess
from pathlib import Path

from xy_forever.common import sha256_hex

from .toolchain import CXX_FLAGS, authenticate

SOURCE = Path(__file__).resolve().parents[2]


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
    return result.stdout


def compile_core(out, compiler, tools, commands, names=('ldr',), subdirectory='native', split_sections=False):
    flags = [f for f in CXX_FLAGS if f != '-O2'] + ['-Os', '-fstack-usage']
    # Narrow stage-2 modes need the linker to remove unused helpers from core objects too.
    if split_sections:
        flags += ['-ffunction-sections', '-fdata-sections']
    for name in names:
        invoke(
            [compiler['cxx'], *flags, '-S', SOURCE / subdirectory / (name + '.cpp'), '-o', out / (name + '.s')],
            commands,
        )
        invoke([tools['as'], '-mcpu=bf707', '-o', out / (name + '.o'), out / (name + '.s')], commands)
        (out / (name + '.asm')).write_text(invoke([tools['objdump'], '-dr', out / (name + '.o')], commands))
    return flags


class Jobs:
    """A build's compiles and links. The compiles run side by side (commands keeps their order); every link first
    waits for them all. A file compiled again (other defines) first waits for the earlier compile of it."""

    def __init__(self, out, compiler, tools, commands, flags, gc_modules):
        self.out, self.compiler, self.tools, self.commands, self.flags = out, compiler, tools, commands, flags
        self.gc_modules = gc_modules  # modules at their size limit: --gc-sections may drop their unused functions
        self.pool, self.pending, self.outputs = concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4), [], set()

    def cpp(self, name, path, defines=()):
        sections = (
            ['-ffunction-sections', '-fdata-sections']
            if name in ('cold_storage', 'boot_services', 'retained_lookup')
            else []
        )
        # The module is at its size limit: let --gc-sections drop unused
        # functions of the XY Forever modules.
        if name in self.gc_modules:
            sections = ['-ffunction-sections', '-fdata-sections']
        out, tools = self.out, self.tools
        self.submit(
            [
                self.compiler['cxx'],
                *self.flags,
                *sections,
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
