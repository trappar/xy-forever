"""Freestanding module groups shared by the product builder. No stock-call policy."""

TFW_CHECK_MODULES = ('tfw_check', 'tfw', 'tfw_signature', 'p224', 'aes', 'zip')
JSON_MODULES = ('json',)
TFW_TARGET_MODULES = ('otp_keys', 'tfw_device_check', 'tfw_import_source')
PACK_MODULES = ('pack_manifest',)  # content packs' vendor manifests (sound_pack_archive.hpp)
MENU_STATE_MODULES = ('mods', 'mods_view', 'mods_io', 'open_xy_mods')
# The USB service's translation units (target/menu/usb_menu*.cpp): built and linked together, each with its defines.
USB_MENU_MODULES = (
    'usb_menu',
    'usb_menu_transport',
    'usb_menu_stage2',
    'usb_menu_menu_log',
    'usb_menu_files',
    'usb_menu_file_write',
    'usb_menu_stream',
    'usb_menu_job_slot',
    'usb_menu_content',
    'usb_menu_workspace',
    'usb_menu_test_mods',
    'usb_menu_adopt',
    'usb_menu_adopt_content',
    'usb_menu_adopt_step',
    'usb_menu_adopt_set_step',
    'usb_menu_mtp_session',
    'usb_menu_pack_import',
    'usb_menu_pack_members',
    'usb_menu_pack_plan',
    'usb_menu_pack_take',
    'usb_menu_settings',
    'usb_menu_open_xy',
    'usb_menu_mods_page',
    'usb_menu_pack_list',
    'usb_menu_pack_list_save',
    'usb_menu_reports',
    'usb_menu_install',
    'usb_menu_uninstall',
    'usb_menu_entry',
    'usb_menu_composite',
    'usb_menu_home',
)
# Its units build as C++17, so a header's XYF_SHARED_CONST constants (native/shared_const.hpp) are one copy among
# them, not one per unit (the other modules: gnu++11, a copy each).
USB_MENU_FLAGS = ('-std=gnu++17',)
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
        'catalog',
        'crc32',
        'pages',
        'frame',
        'gfx',
        'menu',
        'menu_view',
        'tutorial',
        'tutorial_view',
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


# The Python files the firmware build runs: xyf_build.py and what it imports (by path from the repository). Only these are
# firmware inputs (fingerprint, turbo.json, .github/filters.yml's site, pages.yml), so editing the rest (xyf.py, the
# host tools) never rebuilds the firmware. tests/test_firmware_cache.py fails when this list and xyf_build's imports
# differ.
BUILD_PYTHON = (
    'clients/python/src/xy_forever/__init__.py',
    'clients/python/src/xy_forever/common.py',
    'clients/python/src/xy_forever/ldr.py',
    'clients/python/src/xy_forever/usb_proto.py',
    'clients/python/src/xy_forever/usb_proto_ids.py',
    'xyf_dev/__init__.py',
    'xyf_dev/build/__init__.py',
    'xyf_dev/build/ble_audit.py',
    'xyf_dev/build/build_formats.py',
    'xyf_dev/build/build_modules.py',
    'xyf_dev/build/compile.py',
    'xyf_dev/build/emmc_audit.py',
    'xyf_dev/build/managed_link_audit.py',
    'xyf_dev/build/otp_audit.py',
    'xyf_dev/build/outer.py',
    'xyf_dev/build/release.py',
    'xyf_dev/build/smmr_audit.py',
    'xyf_dev/build/stage2_audit.py',
    'xyf_dev/build/stock_facts.py',
    'xyf_dev/build/toolchain.py',
    'xyf_dev/build/xyf_build.py',
    'xyf_dev/build/xyf_stage2.py',
    'xyf_dev/paths.py',
)


def own_sources(source, suffixes):
    """Build fingerprints include pinned vendor code and its provenance/license."""
    files = [p for d in ('target', 'native') for p in (source / d).rglob('*') if p.is_file() and p.suffix in suffixes]
    files += [source / name for name in BUILD_PYTHON if '.py' in suffixes]
    files += [source / 'pins/toolchains.json', source / 'pins/stock_facts.json']
    files += [p for p in (source / 'third_party').rglob('*') if p.is_file()]
    return sorted(str(p.relative_to(source)) for p in files)
