"""Source groups built by the device simulator: target/ (TARGET_SOURCES, the hosted ones), native/, sim/."""

TARGET_SOURCES = (
    'usb_service',
    'usb_proto',
    'storage_server',
    'file_engine',
    'file_client',
    'menu_link',
    'file_boot',
    'cold_storage',
    'retained_lookup',
    'cold_heap',
    'peer_services',
    'xyf_library',
    'xyf_cold_library',
    'xyf_manifest',
    'xyf_package_record',
    'xyf_recognise',
    'xyf_filelist',
    'xyf_catalog',
    'xyf_state',
    'xyf_state_write',
    'xyf_store',
    'xyf_crc32',
    'boot_services',
    'otp_keys',
    'tfw_device_check',
    'tfw_import_source',
    'xyf_stage2',
    'stage2_main',
    'xyf_menu',
    'xyf_mods',
    'xyf_mods_io',  # the menu's saved inputs and the boot plan
    'ui_pages',
    'ui_gfx',  # the bar's scale() (nothing is drawn)
    'knob_input',  # the knob reader
    'mtp_session',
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
SIM_SOURCES = ('clock', 'runtime', 'link', 'stock', 'devices', 'boot', 'stage2')
