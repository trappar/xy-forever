"""The package's version (hatchling reads __version__; docs/operating/pypi.md): XYF_VERSION when scripts/dev/xyf_dist.py
builds it, else FLOOR, as in a checkout. Not part of the package."""

import os

FLOOR = '0.2.0'  # the lowest the next normal version may be: scripts/dev/xyf_dist.py version picks the real one
__version__ = os.environ.get('XYF_VERSION') or FLOOR
