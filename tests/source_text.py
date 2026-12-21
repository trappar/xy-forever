"""A source file as one text with its included parts inlined; the USB service's sources as one text.

target/boot/file_boot.cpp (and others) include their parts (*.ipp) where their text was. Tests that read such a
file as text read unit_text(path): the same text as before the split, whatever the parts are. The USB service is
several translation units (target/menu/usb_menu*.cpp, their headers): usb_menu_text() reads them all.
"""

import re
from pathlib import Path

MENU = Path(__file__).resolve().parents[1] / 'target/menu'

PART = re.compile(r'^#include "(\w+\.ipp)".*\n', re.M)
HEADER = '// Part of '  # each part's first line says what it is part of


def unit_text(path):
    """The file's text, each #include of a .ipp part (beside it) replaced by that part less its header line."""
    path = Path(path)

    def part(match):
        text = (path.parent / match.group(1)).read_text()
        return text.split('\n', 1)[1] if text.startswith(HEADER) else text

    return PART.sub(part, path.read_text())


def usb_menu_text(menu=MENU):
    """The USB service's units (target/menu/usb_menu*.cpp), then their own headers (usb_menu_*.hpp; not the public
    usb_menu.hpp), as one text: a function's definition comes before its declaration."""
    files = sorted(Path(menu).glob('usb_menu*.cpp')) + sorted(Path(menu).glob('usb_menu_*.hpp'))
    return ''.join(p.read_text() for p in files)
