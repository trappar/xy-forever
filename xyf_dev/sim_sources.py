"""Source groups built by the device simulator: target/ (TARGET_SOURCES, the hosted ones, by path under target/),
native/, host/sim/."""

from .build.build_modules import USB_MENU_MODULES

TARGET_SOURCES = (
    *('menu/' + name for name in USB_MENU_MODULES),
    'usb/usb_proto',
    'link/storage_server',
    'link/file_engine',
    'link/file_client',
    'link/menu_link',
    'boot/file_boot',
    'boot/cold_storage',
    'platform/retained_lookup',
    'platform/cold_heap',
    'link/peer_services',
    'boot/library',
    'boot/cold_library',
    'records/manifest',
    'records/package_record',
    'records/recognise',
    'records/filelist',
    'boot/catalog',
    'records/state',
    'records/state_write',
    'records/store',
    'platform/crc32',
    'platform/boot_services',
    'platform/otp_keys',
    'content/tfw_device_check',
    'content/tfw_import_source',
    'boot/stage2',
    'boot/stage2_main',
    'ui/menu',
    'ui/mods',
    'boot/mods_io',  # the menu's saved inputs and the boot plan
    'ui/pages',
    'ui/gfx',  # the bar's scale() (nothing is drawn)
    'ui/knob_input',  # the knob reader
    'usb/mtp_session',
)
NATIVE_SOURCES = (
    'ldr',
    'hash',
    'json',
    'trace_slot',
    'trace_slot_zero',
    'peer_boot',
    'inflate',
    'tfw_check',
    'tfw',
    'tfw_signature',
    'p224',
    'aes',
    'zip',
    'pack_manifest',  # content packs' vendor manifests
    'mtp_responder',
    'fat_volume',  # #513: FatFs, /fat32's provider on A
)  # the MTP responder; not memory.cpp: the host's libc serves memcpy and the rest (its byte loops took every copy, the
# stock image's at each processor start among them, a byte at a time)
SIM_SOURCES = ('clock', 'runtime', 'link', 'stock', 'devices', 'key_ui', 'boot', 'stage2')
