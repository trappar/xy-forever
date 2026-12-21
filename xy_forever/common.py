"""Helpers every part of XY Forever's Python shares: the refusal error, SHA-256 and CRC-32 text, the power-cycle line."""

import hashlib
import zlib

# How to reach the menu when the OP-XY does not answer: the one wording every tool and the device pass print.
POWER_ON_WITH_PLAY = 'power off, then power on holding PLAY'


class Refused(Exception):
    """What was asked for is not done: the message says why, in plain words. Every tool's callers catch this one."""


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


def crc32_hex(data):
    """The CRC-32 of data as 8 lowercase hex digits (a manifest's crc32 field)."""
    return '%08x' % (zlib.crc32(data) & 0xFFFFFFFF)
