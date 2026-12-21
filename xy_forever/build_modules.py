"""Freestanding module groups shared by the product builder. No stock-call policy."""

TFW_CHECK_MODULES = ('tfw_check', 'tfw', 'tfw_signature', 'p224', 'aes', 'zip')
JSON_MODULES = ('json',)
TFW_TARGET_MODULES = ('otp_keys', 'tfw_device_check', 'tfw_import_source')
PACK_MODULES = ('pack_manifest',)  # content packs' vendor manifests (sound_pack_archive.hpp)
MENU_STATE_MODULES = ('mods', 'mods_view', 'mods_io')
USB_STORAGE_MODULES = (
    'usb_proto',
    'store',
    'state',
    'state_write',
    'filelist',
    'manifest',
    'recognise',
)
GC_MODULES = (
    (
        'inflate',
        'stage2',
        'store',
        'state',
        'state_write',
        'library',
        'cold_library',
        'catalog',
        'crc32',
        'ui_pages',
        'ui_frame',
        'ui_gfx',
        'menu',
        'menu_view',
        'manifest',
        'package_record',
        'recognise',
        'usb_proto',
        'filelist',
    )
    + JSON_MODULES
    + TFW_TARGET_MODULES
    + TFW_CHECK_MODULES
    + PACK_MODULES
    + MENU_STATE_MODULES
)


def target_file(source, name):
    """target/<area>/<name>: a file name is unique across target/'s area folders."""
    (path,) = (source / 'target').glob('*/' + name)
    return path


def compile_tfw(cpp, source):
    for name in TFW_CHECK_MODULES:
        cpp(name, source / ('native/' + name + '.cpp'))
    for name in TFW_TARGET_MODULES:
        cpp(name, target_file(source, name + '.cpp'))


# The Python modules the firmware build runs: xyf_build and what it imports. Only these are firmware inputs
# (fingerprint, turbo.json, .github/filters.yml's site, pages.yml), so editing the rest (xyf.py, the host tools)
# never rebuilds the firmware. tests/test_firmware_cache.py fails when this list and xyf_build's imports differ.
BUILD_PYTHON = (
    '__init__',
    'build_formats',
    'build_modules',
    'compile',
    'ldr',
    'managed_link_audit',
    'otp_audit',
    'outer',
    'paths',
    'probe_report',
    'release',
    'smmr_audit',
    'stage2_audit',
    'stock_facts',
    'usb_proto',
    'usb_proto_ids',
    'xyf_build',
    'xyf_stage2',
)


def own_sources(source, suffixes):
    """Build fingerprints include pinned vendor code and its provenance/license."""
    files = [p for d in ('target', 'native') for p in (source / d).rglob('*') if p.is_file() and p.suffix in suffixes]
    files += [source / 'xy_forever' / (name + '.py') for name in BUILD_PYTHON if '.py' in suffixes]
    files += [source / 'toolchains.json', source / 'stock_facts.json']
    files += [p for p in (source / 'third_party').rglob('*') if p.is_file()]
    return sorted(str(p.relative_to(source)) for p in files)
