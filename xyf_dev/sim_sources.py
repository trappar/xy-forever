"""Source groups built by the device simulator: target/ (TARGET_SOURCES, the hosted ones, by path under target/),
native/, host/sim/."""

from .build.build_modules import USB_MENU_MODULES

TARGET_SOURCES = (
    *('menu/' + name for name in USB_MENU_MODULES),
    'usb/usb_proto',
    'link/storage_server',
    'link/file_engine',
    'link/file_client',
    'link/ble_journal',
    'link/emmc_probe',
    'link/emmc_status',
    'link/menu_link',
    'boot/file_boot',
    'boot/hand_over',
    'boot/cold_storage',
    'platform/retained_lookup',
    'platform/cold_heap',
    'link/peer_services',
    'boot/library',
    'records/manifest',
    'records/package_record',
    'records/recognise',
    'records/filelist',
    'boot/catalog',
    'records/state',
    'records/state_write',
    'records/store',
    'platform/crc32',
    'platform/copy',
    'platform/decimal',
    'content/blob',
    'content/content',
    'platform/boot_services',
    'platform/otp_keys',
    'content/tfw_device_check',
    'content/tfw_import_source',
    'content/open_xy_mods',
    'boot/stage2',
    'boot/stage2_main',
    'ui/menu',
    'ui/tutorial',
    'ui/mods',
    'boot/mods_io',  # the menu's saved inputs and the boot plan
    'ui/pages',
    'ui/gfx',
    'ui/menu_view',  # the menu's pages, drawn for a test that asks (host/sim/key_ui.cpp)
    'ui/knob_input',  # the knob reader
    'ui/ble_uart',
    'ui/ble_sender',
    'ui/battery',  # the battery's readings and the LED
    'usb/mtp_session',
)
NATIVE_SOURCES = (
    'text',
    'ble_wire',
    'ble_image',
    'ble_update',
    'ldr',
    'hash',
    'json',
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
    'fat_volume',  # FatFs, /fat32's provider on A
)  # the MTP responder; not memory.cpp: the host's libc serves memcpy and the rest (its byte loops took every copy, the
# stock image's at each processor start among them, a byte at a time)
SIM_SOURCES = (
    'clock',
    'runtime',
    'link',
    'stock',
    'devices',
    'key_ui',
    'frame',
    'boot',
    'stage2',
    'ble_model',
    'ble_board',
)
