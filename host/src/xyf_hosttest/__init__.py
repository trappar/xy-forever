"""XY Forever's native code built for the host: `uv sync` builds it, incrementally (host/CMakeLists.txt).

module(name): the nanobind submodule bind/NAME.cpp makes (host/CMakeLists.txt lists each one's sources).
DOCTEST: the doctest binary with every C++ unit test (tests/test_doctest.py runs it).
program(name): a program or loadable library built on its own (xyf_program): a test's variant, a host tool, the
simulator.
"""

import json
from pathlib import Path

DOCTEST = Path(__file__).with_name('doctest')
_programs = None


def module(name):
    """The submodule bind/NAME.cpp binds."""
    from . import _native

    return getattr(_native, name)


def program(name):
    """The path of the program or library xyf_program(NAME) built."""
    global _programs
    if _programs is None:
        _programs = json.loads(Path(__file__).with_name('programs.json').read_text())
    return Path(__file__).with_name('bin') / _programs[name]
