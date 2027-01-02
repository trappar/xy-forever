#!/usr/bin/env python3
"""Build and verify XY Forever candidates (os.ldr) for the NAND boot partition.

    uv run xyf-build --xyf-product --out DIR    build a mode into DIR (a fresh folder)
    uv run xyf-build --verify --out DIR         re-check a build (its mode from the manifest)

Modes: --xyf-product (the product, boot model v3, its stage 2 ABI 3); --xyf-frames (the measuring build, the product plus the frame log);
--xyf-uninstall-rehearsal (the product whose uninstall skips the stock boot write); the device
test --xyf-crash-trigger.
"""

import argparse
import itertools
import json
import re
import struct
import zlib

from xy_forever import usb_proto
from xy_forever.common import sha256_hex
from xyf_dev.build import release, stock_facts
from xyf_dev.build import xyf_stage2 as S2
from xyf_dev.build.ble_audit import BLE_SEND, check_releases, check_sender
from xyf_dev.build.build_formats import Firmware, elf32, require
from xyf_dev.build.build_modules import (
    JSON_MODULES,
    MENU_STATE_MODULES,
    PACK_MODULES,
    TFW_CHECK_MODULES,
    TFW_TARGET_MODULES,
    USB_MENU_MODULES,
    USB_STORAGE_MODULES,
    compile_tfw,
    target_file,
)
from xyf_dev.build.build_modules import own_sources as build_sources
from xyf_dev.build.compile import SOURCE, Jobs, compile_core, toolchain
from xyf_dev.build.emmc_audit import check_emmc
from xyf_dev.build.managed_link_audit import HARDLINK_CREATOR, check_hardlink_scope, check_state_write
from xyf_dev.build.otp_audit import ModuleListing, check_otp_data, check_otp_rules, check_packed_otp_data
from xyf_dev.build.outer import package, verify_outer
from xyf_dev.build.smmr_audit import check_smmr_reads
from xyf_dev.build.stage2_audit import STAGE2_ENTER, STAGE2_WINDOW, check_stage2_image, stage2_enter_sites
from xyf_dev.paths import STOCK_121, private_output

# The cold module's layout (target/boot/cold_layout.hpp), in every mode: a 544 KiB code window, then the 16 KiB stack.
# The whole reservation lies in FREE_GAP (check_memory_map).
MODULE, WIDE_STACK, WIDE_STACK_END = 0x8AB00000, 0x8AB88000, 0x8AB8C000

# The build modes. A build is named by its image (the first 8 hex digits of its candidate's SHA-256) and carries the
# release version (xyf_dev/build/release.py).
MODES = (
    'xyf-product',
    # The crash trigger test build: the product plus diag.crash (XYF_CRASH_TRIGGER), a fault on purpose.
    'xyf-crash-trigger',
    # The measuring build: the product plus the frame log (FRAMES_MODE).
    'xyf-frames',
    # The test of the display's refresh signal (SIGNAL_MODE).
    'xyf-signal',
    # The uninstall rehearsal: the product whose uninstall skips the stock boot write (REHEARSAL_MODE).
    'xyf-uninstall-rehearsal',
    # The failure test of the start without a restart (HAND_OVER_FAULTS_MODE).
    'xyf-hand-over-faults',
    'xyf-ble-probe',
    # The product's Bluetooth update with sending off (BLE_SENDER_IN): it stops before the erase.
    'xyf-ble-sender',
    'xyf-emmc-probe',
    'xyf-emmc-status',
)
MANIFEST_SCHEMA = 2  # 2: no build number; version and image. --verify refuses another schema.


def hello_defines(mode):
    """The release version and mode name in the USB service's hello text (usb_proto_ids.hpp)."""
    return release.defines() + ('-DXYF_BUILD_MODE="%s"' % mode[len('xyf-') :],)


def image_name(candidate_sha256):
    """A build's name: the first 8 hex digits of its candidate's SHA-256 (hello image=, builds/<image>/)."""
    return candidate_sha256[:8]


# File boot's stock storage entry points allowed through cold_storage's fresh
# read-only path (the set an earlier storage-boot module used, which also
# listed directories; file boot needs only construct/mount/open/read/close).
STORAGE_CALLS = {
    '889f963e',
    '889f9982',
    '889fae2e',
    '889faf3c',
    '889faffa',
    '889fb02c',
    '889fb50c',
    '889fb5e6',
    '889fb6fa',
    '889fb928',
    '889fbfe6',
    '889fbffc',
    '889fa848',
    '88a0145e',
    '88a00f26',
    '88a00c90',
    '88a00d00',
}
# The three of them that read one object (its stat record, its full name, its header): only from storage_server::a_side's wrappers, for
# a blob A's table found (storage_server_blobs.ipp). CRC gate: the engine's spans (mtp_spans.hpp).
A_OBJECT_CALLS = {'889fa848', '88a0145e', '88a00f26'}
A_OBJECT_CALLERS = ('11object_name', '11object_stat', '11object_load')
# File boot's staging/scratch reservation (outside the retained heap arena).
FILE_STAGING = (0x8B800000, 0x8C000000)
# Stock entry points reached from the key UI (all inside KEY_UI spans).
KEY_UI_CALLS = {'88a245dc', '88a24922', '88a35e82', '88a3426a', '889eed4c', '889efa6a'}
# The battery's messages to the PSoC (battery.cpp): stock's send without a wait, an L1 instruction target, so allowed by
# address only, like PEER_L1_CALLS.
BATTERY_L1_CALLS = {'11a070c0'}
# Stock entry points reached from the peer link probe (peer_services.cpp).
# DDR targets lie inside its identity() CRC spans; the two L1 instruction targets
# (11a04f78 GPIO direction, 11a0060c request submit) cannot be read by cold data
# loads (device runs that tried stalled), so they are allowed by address only.
PEER_CALLS = {
    '11a04f78',
    '88a304c4',
    '88a3046c',
    '889f533a',
    '889f53ae',
    '889f537a',
    '889f52f4',
    '889f4e3e',
    '889f52c0',
    '88a30798',
    '889f5010',
    '88a319fa',
    '889f5db0',
    '889f626c',
    '889f4e82',
    '11a0060c',
    '889f65a4',
    '889f87d4',
    '889f8872',
    '889f4f10',
    '889f6508',
    '889f562e',
    '889f5e38',
}
PEER_L1_CALLS = {'11a04f78', '11a0060c'}
# Remote read: stock entries called by storage_server.cpp on a: provider registration and
# the three allowlisted executors (+ posix close for leftover handles).
SERVER_CALLS = {'889f3910', '889f76ca', '889f6fea', '889f6cd6', '889f285a'}
# a's own posix calls for the dev-menu marker check (storage_server.cpp: stat 889f3516 in
# stat_into, open 889f3b50 "wb" in restore_marker, close 889f285a there and in close_handles). On a
# they reach yaffs directly (role 0). Scoped: loaded only by storage_server::a_side stock wrappers,
# called only from those three functions (check_scoped_calls).
A_MARKER_CALLS = {'889f3516', '889f3b50', '889f285a'}
A_MARKER_CALLERS = ('9stat_into', '14restore_marker', '13close_handles')
# yaffs rename on a (889fa834 -> yaffsfs rename 889fa604), the commit step
# of #4. Changing this list needs the developer's explicit yes (docs/SAFETY.md). Allowed only through a storage_server::a_side wrapper; not
# called yet. CRC gate: the server spans.
A_RENAME_CALLS = {'889fa834'}
# #6: the yaffs lookup 889fa2be find(relative, path, depth, equivalent, &parent, &notdir, &loop) on a, called only
# from the final-link guard final_link_reaches_inbox (storage_server_marker.ipp). Admitted by the developer's
# explicit yes (docs/SAFETY.md), that one caller only. CRC gate: the server spans (889f9300+2e00).
A_FIND_CALLS = {'889fa2be'}
A_FIND_CALLERS = ('24final_link_reaches_inbox',)
# The bootloader's eMMC sector calls on a (one sector 88a08558 read / 88a08566 write, a run 88a08574 read /
# 88a08582 write), for /fat32 only: called only from storage_server::a_side::fat_sectors, which refuses any run
# outside the /fat32 region (native/fat_region.hpp). Admitted for /fat32 with the developer's yes (docs/SAFETY.md).
# CRC gate: the FAT spans (storage_server_fat.ipp).
A_FAT_CALLS = {'88a08558', '88a08574', '88a08566', '88a08582'}
A_FAT_CALLERS = ('11fat_sectors',)
# B's own timed file client (file_client.cpp; changing this list needs the
# developer's explicit yes, docs/SAFETY.md) builds its requests with the five stock request builders (path 889f8d22, read
# 889f6c5c, write 889f8c10, query 889f8e36, readdir 889f88ac; the partition builder 889f87d4 is a
# peer call) and submits them on its session's slot. Builders only: none of them waits. Scoped:
# loaded only by file_client stock wrappers, called only from file_client. CRC gate: the client
# spans (= peer spans 0 and 1).
FILE_CLIENT_CALLS = {'889f8d22', '889f6c5c', '889f8c10', '889f8e36', '889f88ac'}
# The 12 stock role-1 posix client calls b used before its own file client (mount, open, read, lseek, close,
# unmount, write, mkdir; an early self-test's statfs, stat, opendir, readdir): each ends in
# 889f869e -> 889f7b12, which waits on a with no bound. None may be a b call again; open, close and
# stat stay for a only (A_MARKER_CALLS).
REMOVED_CLIENT_CALLS = {
    '889f7692',
    '889f3b50',
    '889f2924',
    '889f297c',
    '889f285a',
    '889f67e8',
    '889f28b8',
    '889f3320',
    '889f366a',
    '889f3516',
    '889f41e6',
    '889f439a',
}
# XY Forever USB service (target/menu/usb_menu*.cpp): smxUSBD start/stop, CDC
# callback/available/read/write, boot partition capacity/writer/select/read-back on b,
# install executors on a, and the stock RCU reset (L1, called, never read).
USB_CALLS = {
    '88a35044',
    '88a34fec',
    '88a12c7c',
    '88a13328',
    '88a1334a',
    '88a132f6',
    '889f65f0',
    '88a06a7e',
    '889f683c',
    '889f6a6a',
    '889f6abe',
    '889f6b7c',
    '889f6dca',
    '11a03518',
}
USB_L1_CALLS = {'11a03518'}  # the stock RCU reset
# USB stack functions only (docs/hardware/usb.md; changing this list needs the developer's
# explicit yes, docs/SAFETY.md): our MTP function driver (target/usb/mtp_usb_stock.cpp, built only with XYF_MTP_USB,
# product and test modes): register 88a09d5c / unregister 88a09d44 the slot driver, allocate urb+buffer
# 88a092ee, submit IN 88a08f24, recycle OUT 88a08f08, free 88a09418, kick an idle endpoint 88a094aa,
# service a parked RX packet 88a0ba08. Start/stop are USB_CALLS. Reach: USB core and the stock
# heap only. The product allows these calls with spans (scripts/re/spans.py) checked at build and boot.
# The two kicks run interrupt-path code from the main loop, so they are admitted
# separately: 88a094aa (kick: finishes a sent transfer, takes the next from the queue) and 88a0ba08
# (services reception for an endpoint), MTP only, first in a test build with one device test before
# the normal build; changing this needs the developer's explicit yes (docs/SAFETY.md).
# 88a0ba08 never for endpoint 0 (mtp_usb_stock.cpp refuses every endpoint but our bulk OUT before the call).
MTP_USB_CALLS = {'88a09d5c', '88a09d44', '88a092ee', '88a08f24', '88a08f08', '88a09418', '88a094fa'}
MTP_USB_KICK_CALLS = {'88a094aa', '88a0ba08'}
# 188: the composite is the product. MTP_USB_CALLS and MTP_USB_KICK_CALLS (nine) plus start(0x200) (88a35044,
# already in USB_CALLS) are in the product's allowed set: USB stack functions only, any stock USB function for
# MTP, the kicks included; changing this list needs the developer's explicit yes (docs/SAFETY.md). Admitted
# only with the MTP spans verified plus the driver's own span set (target/spans/mtp_usb_spans.hpp: TX start
# 88a0c0b0, reached via 88a08f24; endpoint setup 88a0c12e, reached via 88a094fa), both checked here against the stock image and on B at every boot before
# the start (usb_menu probe_spans: a failed check starts the stock serial instead).
MTP_USB_DEFINES = ('-DXYF_MTP_USB=1',)
# diag.crash (target/menu/usb_menu_entry.cpp, key_ui_crash.ipp) only in this test mode; never the product.
CRASH_TRIGGER_MODE, CRASH_TRIGGER_DEFINES = (
    'xyf-crash-trigger',
    ('-DXYF_CRASH_TRIGGER=1',),
)  # the MTP session on the composite's MTP interface
MTP_USB_TX_START_SPAN = (0x88A0C0B0, 0x80)
# The frame log (target/diag/frame_log.hpp, key_ui Frames FRM1 version 3) is for measuring, never the product:
# FRAMES_MODE is the product plus XYF_FRAME_LOG, installable (`mise run build-frames`, scripts/device/paces.py). The verifier
# refuses the log in every other mode.
FRAMES_MODE, FRAMES_DEFINES = 'xyf-frames', ('-DXYF_FRAME_LOG=1',)
# Full-rate motion uses the panel's refresh signal in every device build. Only the signal test has the probes and bars.
DISPLAY_DEFINES = ('-DXYF_DISPLAY_SYNC=1',)
SIGNAL_MODE = 'xyf-signal'
SIGNAL_DEFINES = (*FRAMES_DEFINES, '-DXYF_SIGNAL_PROBE=1')
FRAMES_IN = (FRAMES_MODE, SIGNAL_MODE)
# The uninstall rehearsal (target/menu/usb_menu_uninstall.cpp un_flash), for iterating on the uninstall with no hands:
# every step and screen of the uninstall but the stock boot write, then the tree removed and a restart into the menu,
# where the first start runs (XY Forever stays in the boot partition). REHEARSAL_MODE is the product plus
# XYF_UNINSTALL_REHEARSAL, installable (`mise run build-rehearsal`, scripts/device/uninstall_rehearsal.py). The verifier
# refuses it in every other mode: the product's uninstall always writes.
REHEARSAL_MODE, REHEARSAL_DEFINES = 'xyf-uninstall-rehearsal', ('-DXYF_UNINSTALL_REHEARSAL=1',)
REHEARSAL_IN = (REHEARSAL_MODE,)
# The start without a restart (target/boot/hand_over.hpp): cold.hpp warm_level, in every image's descriptor.
WARM_LEVEL = 1
# Only its stub (hand_over_stub.s) may go where nothing else goes:
# the boot ROM's loader, the entry; and only xyf_hand_over_enter to the stub's copy at the start of HAND_OVER.
HAND_OVER_TARGETS = {
    '04000008': 'xyf_hand_over_stub',
    '11a00000': 'xyf_hand_over_stub',
    '8ac08000': 'xyf_hand_over_enter',
}
# Its failure test: the product plus diag.hand_over_fault, which makes one chosen step of it fail
# (scripts/device/start_without_restart.py). The verifier refuses it in every other mode.
HAND_OVER_FAULTS_MODE, HAND_OVER_FAULTS_DEFINES = 'xyf-hand-over-faults', ('-DXYF_HAND_OVER_FAULTS=1',)


def mtp_usb_pid():
    """The PID in target/usb/mtp_usb.cpp's DevInfo (0 = placeholder)."""
    return mtp_usb_ids()[1]


def mtp_usb_ids():
    """(VID, PID) in target/usb/mtp_usb.cpp's DevInfo."""
    m = re.search(
        r'const DevInfo kDevInfo = \{\w+, \d+, \d+, 0, 0x([0-9a-f]{4})u, 0x([0-9a-f]{4})u,',
        target_source('mtp_usb.cpp'),
    )
    require(m is not None, 'MTP USB DevInfo not found')
    return int(m.group(1), 16), int(m.group(2), 16)


# The composite's pair, every device build alike. Until 189-001: pid.codes' test pair 1209:0001
# while the shipping pair was undecided. Since then: the stock pair 2367:0021 (teenage engineering's, as the
# stock MTP and CDC drivers declare it; kept for good).
MTP_USB_IDS = (0x2367, 0x0021)


def check_mtp_usb(boot, targets):
    """Gate for the MTP USB driver's stock calls (kicks too): its ids, spans checked."""
    used = targets & (MTP_USB_CALLS | MTP_USB_KICK_CALLS)
    if not used:
        return set()
    require(mtp_usb_pid() != 0, 'MTP USB PID is still the 0x0000 placeholder')
    require(mtp_usb_ids() == MTP_USB_IDS, 'MTP USB build without the decided pair 2367:0021')
    own = mtp_usb_spans()
    require(any((a, n) == MTP_USB_TX_START_SPAN for a, n, _ in own), 'MTP USB spans lack the TX start span')
    spans = mtp_spans() + own
    check_spans(boot, spans, 'MTP USB', MTP_USB_CALLS | MTP_USB_KICK_CALLS, spans)
    return MTP_USB_CALLS | MTP_USB_KICK_CALLS


# Never reachable from any build: SPI-NOR erase/write, SPI metadata, the
# updater orchestrator and its bootloader/companion/spiboot handlers.
# The stock .tfw pipeline (handle_tfw 88a25d28, extract-all 88a25c6c, its
# load/run steps 88a2901a/88a28cfc/88a27d00, file decrypt 88a196cc/88a18cae, verify driver
# 88a1871c), the update-mode RAM disk 88a14820, the SPI metadata parse 11a05340 and gate setter
# 88a34ed0, the generic dispatcher 88a21456 (it reaches the metadata writer); and the two boot-ROM
# entries beside the OTP read and init that the stock bootloader does not use for keys: 0400004c
# (called only by 88a2123c, selector 0x13 with a 16-byte in/out buffer) and 04000050 (never called
# by the 1.2.1 bootloader: unknown, the likeliest place of an OTP program entry). Writing OTP is
# a brick path (SAFETY.md).
EMMC_PROBE_MODE = 'xyf-emmc-probe'
EMMC_STATUS_MODE = 'xyf-emmc-status'
BLE_PROBE_MODE = 'xyf-ble-probe'
BLE_SENDER_MODE = 'xyf-ble-sender'
BLE_SENDER_IN = ('xyf-product', BLE_SENDER_MODE)  # the product sends, the other stops before the erase
BLE_SENDER_OBJECTS = ('ble_image', 'ble_wire', 'ble_uart', 'ble_journal', 'ble_sender')
BLE_UART_CALLS = {'11a049aa', '11a04b42', '11a04b88', '11a04c80'}
BLE_PROBE_OBJECTS = ('ble_uart', 'ble_wire')
FORBIDDEN_TARGETS = {
    # The stock eMMC command, poll and flush paths are unbounded or discard errors.
    '88a08322',
    '88a0826c',
    '88a07734',
    '88a08076',
    '88a065dc',
    '88a066ce',
    '88a067ac',
    '88a0604c',
    # Stock Nordic dispatch, update and exit paths. Only the diagnostic may call raw UART1.
    '11a09582',
    '88a26e7e',
    '88a26f5e',
    '88a23a28',
    '88a2366a',
    '88a2374c',
    '88a2383e',
    '11a07412',
    '88a2411a',
    '88a3561e',
    '11a062c6',
    '11a06376',
    '11a06470',
    '11a05312',
    '88a2863c',
    '88a2775e',
    '88a2830e',
    '88a2742c',
    '88a2756e',
    '88a26f90',
    '88a26a80',
    '88a27278',
    '88a25d28',
    '88a25c6c',
    '88a2901a',
    '88a28cfc',
    '88a27d00',
    '88a196cc',
    '88a18cae',
    '88a1871c',
    '88a14820',
    '11a05340',
    '88a21456',
    '88a34ed0',
    '0400004c',
    '04000050',
    # the stock role-1 RPC (submit, then spin on the done byte with no bound)
    '889f869e',
    '889f7b12',
}
# Boot ROM (BF707, 0x04000000..): the only entries a module may load or call:
# memcpy 040201c4, and, only with tfw.check, the OTP read 04000048 and init 04000054 of the stock
# OTP wrappers 11a05a1e / 11a05a32 (the two ROM memory-read functions; they read the device's key
# from OTP). Changing this list needs the developer's explicit yes (docs/SAFETY.md).
BOOT_ROM = (0x04000000, 0x04100000)
ROM_TARGETS = {'040201c4', '04000048', '04000054'}  # the OTP pair: tfw.check only
OTP_CALLS = {'04000048', '04000054'}
OTP_READ, OTP_INIT, OTP_INIT_FLAG = 0x04000048, 0x04000054, 0x11B01650  # the flag: stock 11a05a32's guard byte

# The menu's saved configuration and boot plan (target/ui/mods*: the progress screen; target/boot/mods_io*: B's reading), product only.
# The file engine on a (storage_server.cpp; the historical MTP group): the executors
# for the query class (stat/statfs/space), readdir via the sector class and posix write via the
# write class (file_engine decide_request admits only ops 0x22/0x23/0x31, 0x2f and 0x2b there)
# and posix closedir for leftover folder handles.
MTP_CALLS = {'889f72e4', '889f6b7c', '889f6dca', '889f44f4'}
# Stock constructor chain CRC-checked by cold_storage construct_identity().
CONSTRUCT_SPANS = (
    (0x889F963E, 0xC2),
    (0x0803E06C, 0x18),
    (0x88A2EC6C, 0x2BC),
    (0x88A2EF2C, 0x33C),
    (0x889FB24E, 0x6C),
    (0x889F9AD2, 0x10),
)
# Direct read-only YAFFS entry points CRC-checked by cold_storage direct_identity().
DIRECT_SPANS = (
    (0x889FBFE6, 0x16),
    (0x889FB928, 0x18),
    (0x889FB6FA, 0x66),
    (0x889FB50C, 0x12),
    (0x889FB4E2, 0x2A),
    (0x889FB5E6, 0x22),
    (0x889FBFFC, 0x22),
    (0x889F9982, 0xA),
)
# yaffs_write, do_write, writable mount_flags, filesystem_mount, provider_mount.
WRITE_ENTRIES = (0x889FBB0C, 0x889FB940, 0x889FAF26, 0x889F9700, 0x889F75DC)
# XY Forever "set default": the only state write. yaffs_write may be referenced
# there, and only inside Stock121ReadOnlySession::write_state_slot.
# The USB prepared pick (config.startup) is that write (no menu SHIFT+PLAY write).
STATE_WRITE_ENTRY = 0x889FBB0C
# Earlier cold_storage entry points that no build may link (directory listing, non-fresh sessions).
LEGACY_STORAGE_SYMBOLS = (
    'open_directory',
    'next_directory',
    'close_directory',
    'open_file',
    'Stock121ReadOnlySession5begin',
    'storage_shutdown',
)
# The product's stage 2 (ABI 3, target/boot/stage2_main.cpp): its version, and the first stage-1 release
# with the services it needs (min_stage1, a release.code; services only grow). 0x100 = 0.1.0 lies
# above every old build number, which earlier stage 1s compared it with: they refuse it.
STAGE2_SERVICE_VERSION, STAGE2_SERVICE_MIN_STAGE1 = 1, release.code('0.1.0')


L1_CODE = (0x11A00000, 0x11A0C000)  # L1 instruction SRAM: callable, never read (Tests 002/005/006)
SPAN = re.compile(r'\{(0x[0-9a-f]{8})u, ?(0x[0-9a-f]+)u, ?(0x[0-9a-f]{8})u\}')


def target_source(name):
    return target_file(SOURCE, name).read_text()


def parse_spans(text, count, table):
    """Every {address, bytes, crc} entry of a C++ span table; count is exact, or a (minimum,) tuple."""
    spans = [(int(a, 16), int(n, 16), int(c, 16)) for a, n, c in SPAN.findall(text)]
    require(len(spans) > count[0] if isinstance(count, tuple) else len(spans) == count, table + ' span table')
    return spans


def write_spans():
    text = target_source('cold_storage.cpp')
    return parse_spans(
        text[text.index('bool write_identity() {') : text.index('Result Stock121ReadOnlySession::begin_fresh(')],
        12,
        'Write',
    )


def key_ui_spans():
    return parse_spans(target_source('key_ui.cpp'), 5, 'Key UI')


def peer_spans():
    text = target_source('peer_services.cpp')
    return parse_spans(text[text.index('bool identity()') : text.index('bool logs_muted')], 9, 'Peer')


def server_spans():
    text = target_source('storage_server.cpp')
    return parse_spans(text[text.index('const U32 spans[][3]') : text.index('U32 mismatch()')], 7, 'Server')


def usb_spans():
    return parse_spans(target_source('usb_spans.hpp'), (50,), 'USB')


def fat_spans():
    text = target_source('storage_server_fat.ipp')
    return parse_spans(text[text.index('const U32 fat_spans[][3]') : text.index('U32 fat_mismatch()')], 5, 'FAT')


def mtp_spans():
    return parse_spans(target_source('mtp_spans.hpp'), (50,), 'MTP')


def mtp_usb_spans():
    """The MTP USB driver's own spans (target/spans/mtp_usb_spans.hpp)."""
    return parse_spans(target_source('mtp_usb_spans.hpp'), 2, 'MTP USB')


def client_spans():
    text = target_source('file_client.cpp')
    start = text.index('const U32 spans[][3]')
    return parse_spans(text[start : text.index('};', start)], 2, 'File client')


def check_spans(boot, spans, table, calls=(), covered=None):
    """Every span lies outside L1 instruction memory and, when the stock bootloader is read (boot: its bytes, else
    None), matches it; every call is inside a span."""
    image = Firmware(boot) if boot is not None else None
    for address, length, crc in spans:
        require(not L1_CODE[0] <= address < L1_CODE[1], table + ' span reads L1 instruction memory')
        require(
            image is None or zlib.crc32(image.read(address, length)) == crc,
            table + ' span CRC differs from bootloader at ' + hex(address),
        )
    for call in sorted(calls):
        require(
            any(a <= int(call, 16) < a + n for a, n, _ in (spans if covered is None else covered)),
            table + ' call outside its CRC spans: ' + call,
        )


def check_write_spans(boot):
    check_spans(boot, write_spans(), 'Write')


def check_key_ui_spans(boot):
    check_spans(boot, key_ui_spans(), 'Key UI', KEY_UI_CALLS)


def check_peer_spans(boot):
    check_spans(boot, peer_spans(), 'Peer', PEER_CALLS - PEER_L1_CALLS)


def check_server_spans(boot):
    check_spans(
        boot,
        server_spans(),
        'Server',
        SERVER_CALLS | A_MARKER_CALLS | A_RENAME_CALLS | A_FIND_CALLS,
        server_spans() + peer_spans(),
    )


def check_fat_spans(boot):
    check_spans(boot, fat_spans(), 'FAT', A_FAT_CALLS)


def check_client_spans(boot):
    require(set(map(tuple, client_spans())) <= set(map(tuple, peer_spans())), 'File client spans are not peer spans')
    check_spans(boot, client_spans(), 'File client', FILE_CLIENT_CALLS)


def check_usb_spans(boot):
    check_spans(boot, usb_spans(), 'USB', USB_CALLS - USB_L1_CALLS, usb_spans() + server_spans() + peer_spans())


def check_mtp_spans(boot):
    check_spans(
        boot, mtp_spans(), 'MTP', MTP_CALLS | SERVER_CALLS | A_MARKER_CALLS, mtp_spans() + server_spans() + peer_spans()
    )


def check_construct_spans(boot):
    if boot is None:  # no stock bootloader to check against
        return
    image, source = Firmware(boot), target_source('cold_storage.cpp')
    for address, length in CONSTRUCT_SPANS + DIRECT_SPANS:
        require(
            '{0x%08xu, 0x%xu, 0x%08xu}' % (address, length, zlib.crc32(image.read(address, length))) in source,
            'Constructor span CRC differs from bootloader at ' + hex(address),
        )


def check_scoped_calls(raw, addresses, wrapper, callers, what):
    """Each stock entry in addresses is loaded only by stock<> wrappers whose (mangled) name contains
    wrapper, and every function referencing such a wrapper has a name containing one of callers."""
    for address in sorted(addresses):
        users = raw.loaders.get(int(address, 16), ())
        for user in users:
            require(
                wrapper in user and 'stockILj%dE' % int(address, 16) in user,
                '%s entry %s loaded outside its wrappers: %s' % (what, address, user),
            )
            outside = {u for u in raw.referencing_symbols(user) if not any(c in u for c in callers)}
            require(
                not outside, '%s entry %s reached outside its scope: %s' % (what, address, ', '.join(sorted(outside)))
            )


# The look-back of call_targets: 12 lines, except in the MTP responder's member functions (xyf_core::mtp::
# Responder: respond, receive, work, step set up 5-7 arguments for a FileOps callback before the call, 14-22
# lines; those calls load the pointer from memory and resolve as 'indirect').
LOOK_BACK, WIDE_LOOK_BACK, WIDE_LOOK_BACK_PREFIX = 12, 32, '__zn8xyf_core3mtp9responder'


def call_targets(listing):
    """Register-call targets in a lowercased objdump listing: hex addresses,
    'indirect' (P = [mem]) or 'unresolved'. Straight-line look-back only (no
    data flow): stock calls go through tiny noinline wrappers so the address
    load sits beside the call; anything else is unresolved and rejected."""
    targets = set()
    lines = listing.splitlines()
    function = None
    for i, line in enumerate(lines):
        named = re.match(r'^[0-9a-f]{8} <(.+)>:$', line)
        if named:
            function = named.group(1)
        via = re.search(r'(?:call|jump) \((p[0-5])\)', line)
        if not via:
            continue
        if function == STAGE2_ENTER:  # stage 2's validated entry (see stage2_enter_sites)
            targets.add('stage2-enter')
            continue
        reg = via.group(1)
        found = None
        back = WIDE_LOOK_BACK if function and function.startswith(WIDE_LOOK_BACK_PREFIX) else LOOK_BACK
        for previous in reversed(lines[max(0, i - back) : i]):
            plain = previous.split('/*')[0]
            if previous.endswith('>:') or 'rts;' in plain or ('jump' in plain and 'if ' not in plain):
                break
            fields = [f for f in plain.split('\t') if f.strip()]
            code = fields[-1] if len(fields) > 2 else ''
            if reg + ' = [' in code:
                found = 'indirect'
                break
            if reg + '.l = ' in code and reg + '=0x' in previous:
                found = '%08x' % int(re.match(r'[0-9a-f]+', previous.split(reg + '=0x')[1]).group(0), 16)
                break
            if re.search(r'\b' + reg + r' = ', code):
                found = 'unresolved'
                break
        targets.add(found if found else 'unresolved ' + line.split(':')[0].strip())
    return targets


SOURCE_SUFFIXES = ('.cpp', '.hpp', '.ipp', '.inc', '.s', '.py')  # .ipp: a file's included part


def own_sources():
    return build_sources(SOURCE, SOURCE_SUFFIXES)


# Memory map facts the layout is checked against (docs/architecture/boot.md, "Memory map").
RETAINED_ARENA = (0x88A65BF8, 0x8AA65BF4)  # stock allocator arena (table at 0x88a2a4d0, checked below)
BOOT_SOURCE = (0x8A000000, 0x8A810000)  # stock 8 MiB stream read (88a34a12) + margin; our boot copy
JOB_REGION = (0x8B000000, 0x8B800000)  # B's job region (cold_layout.hpp); offline modes' embedded OS
BLOB_TABLE = (0x8AC00000, 0x8AC08000)  # A's table of blobs (cold_layout.hpp)
READ_BUFFER = (0x8AC10000, 0x8AC20000)  # B's read-ahead buffer (cold_layout.hpp)
MODS_LIST = (0x8AC20000, 0x8AC40000)  # B's Mods page (cold_layout.hpp)
SECOND_FRAME = (0x8AC40000, 0x8AC7C000)  # B's second framebuffer (cold_layout.hpp)
SERIAL_RING = (0x8AC80000, 0x8AC82000)  # the serial's receive ring on B (cold_layout.hpp)
TUTORIAL = (0x8AC90000, 0x8ACA0000)  # B's practice tables (cold_layout.hpp)
PACKS = (0x8ACA0000, 0x8ACC0000)  # B's Sound packs page (cold_layout.hpp)
MTP_TABLE = (0x8ACC0000, 0x8AD80000)  # B's MTP objects (cold_layout.hpp)
BOOT_ZERO_REGION = (0x8AD80000, 0x8AD90000)  # zero-initialized cold globals (cold_layout.hpp)
UI_ASSETS = (0x8AD90000, 0x8AD98000)  # B's unpacked font and shapes (cold_layout.hpp)
HAND_OVER = (0x8AC08000, 0x8AC10000)  # the start without a restart: stub, stack, record (cold_layout.hpp)
FRAMEBUFFER = (0x8C000000, 0x8C03C000)  # B's display framebuffer
# No stock code, data or allocation lies here: above the arena, below the job region; the 1.2.1
# bootloader holds no address in it (no immediate, no data word; only 0x8a000000 in 0x8a..0x8c).
FREE_GAP = (RETAINED_ARENA[1], JOB_REGION[0])


def check_memory_map():
    """Layout audit: the module + stack and the stage-2 window lie in FREE_GAP,
    clear of every buffer, and the hand-off copy cannot reach the module or its stack."""

    def apart(a, b):
        return a[1] <= b[0] or b[1] <= a[0]

    busy = (RETAINED_ARENA, BOOT_SOURCE, JOB_REGION, FILE_STAGING, FRAMEBUFFER)
    reserved = (MODULE, WIDE_STACK_END)
    require(
        MODULE < WIDE_STACK < WIDE_STACK_END and WIDE_STACK_END - WIDE_STACK == 0x4000 and not WIDE_STACK_END & 3,
        'Cold layout is not code then a 16 KiB stack',
    )
    require(FREE_GAP[0] <= MODULE and WIDE_STACK_END <= FREE_GAP[1], 'Cold module or stack leaves the free gap')
    require(all(apart(reserved, r) for r in busy), 'Cold module or stack overlaps a buffer')
    require(apart(reserved, STAGE2_WINDOW), 'Stage-2 window overlaps the cold module or stack')
    # Hand-off: the image is copied to the boot source (at most the staging size), and every
    # record it places is refused inside (MODULE, stack end) by cold.cpp's protected range.
    require(
        BOOT_SOURCE[0] + FILE_STAGING[1] - FILE_STAGING[0] <= BOOT_SOURCE[1] <= MODULE,
        'The boot copy can reach the cold module',
    )
    require(
        FREE_GAP[0] <= STAGE2_WINDOW[0] < STAGE2_WINDOW[1] <= FREE_GAP[1]
        and all(apart(STAGE2_WINDOW, r) for r in busy),
        'Stage-2 window leaves the free gap',
    )
    require(
        '{%#xu, XYF_STACK_END}' % MODULE in target_source('cold_policy.inc'),
        'Wide module + stack not protected from the OS',
    )
    # B's job region, A's table of blobs, B's read-ahead buffer, its Mods page's memory, its
    # second framebuffer, its serial's ring, its tutorial's tables and its MTP objects, as the firmware's layout header states them, claimed by nothing else.
    header = target_source('cold_layout.hpp')

    def declared(name):
        return tuple(
            int(re.search(r'#define XYF_%s_%s (0x[0-9a-f]{8})u' % (name, k), header).group(1), 16)
            for k in ('BEGIN', 'END')
        )

    require(
        '#define XYF_STACK_END %#xu\n' % WIDE_STACK_END in header,
        'cold_layout.hpp stack end differs from the memory map',
    )
    require(declared('JOB_REGION') == JOB_REGION, 'cold_layout.hpp job region differs from the memory map')
    placed = (
        (MODULE, WIDE_STACK_END),
        STAGE2_WINDOW,
        BLOB_TABLE,
        READ_BUFFER,
        MODS_LIST,
        SECOND_FRAME,
        SERIAL_RING,
        TUTORIAL,
        PACKS,
        MTP_TABLE,
        BOOT_ZERO_REGION,
        UI_ASSETS,
        HAND_OVER,
    )
    for name, own in (
        ('BLOB_TABLE', BLOB_TABLE),
        ('READ_BUFFER', READ_BUFFER),
        ('MODS_LIST', MODS_LIST),
        ('SECOND_FRAME', SECOND_FRAME),
        ('SERIAL_RING', SERIAL_RING),
        ('TUTORIAL', TUTORIAL),
        ('PACKS', PACKS),
        ('MTP_TABLE', MTP_TABLE),
        ('BOOT_ZERO', BOOT_ZERO_REGION),
        ('UI_ASSETS', UI_ASSETS),
        ('HAND_OVER', HAND_OVER),
    ):
        require(
            declared(name) == own
            and FREE_GAP[0] <= own[0] < own[1] <= FREE_GAP[1]
            and all(apart(own, r) for r in (*busy, *placed) if r != own),
            '%s leaves the free gap or overlaps another reservation' % name,
        )
    require(
        'stub_at = %#xu, stub_max = 0x400u, stack_end = 0x8ac0c000u, record_at = 0x8ac0e000u' % HAND_OVER[0]
        in target_source('hand_over.hpp'),
        'The start without a restart leaves its reservation',
    )
    require(
        all(apart(JOB_REGION, r) for r in busy if r != JOB_REGION)
        and apart(JOB_REGION, STAGE2_WINDOW)
        and apart(JOB_REGION, (MODULE, WIDE_STACK_END))
        and apart(JOB_REGION, BOOT_SOURCE),
        'The job region overlaps another reservation',
    )


def check_boot_reservations(boot):
    check_memory_map()
    if boot is not None:  # the stock bootloader read: its loaded memory and allocator table
        mapped = Firmware(boot)
        for begin, end in (
            (MODULE, WIDE_STACK_END),
            STAGE2_WINDOW,
            BLOB_TABLE,
            READ_BUFFER,
            MODS_LIST,
            SECOND_FRAME,
            SERIAL_RING,
            TUTORIAL,
            PACKS,
            MTP_TABLE,
            BOOT_ZERO_REGION,
            UI_ASSETS,
            HAND_OVER,
            (0x8B000000, 0x8B800000),
            FILE_STAGING,
        ):
            require(
                all(hi <= begin or lo >= end for lo, hi, _ in mapped.segments),
                'Reservation intersects statically loaded old bootloader memory',
            )
        require(
            mapped.read(0x88A2A4D0, 12) == struct.pack('<3I', 0x88A65BF8, 0x1FFFFFC, 0), 'Old allocator table differs'
        )
    require((0x88A65BF8, 0x88A65BF8 + 0x1FFFFFC) == RETAINED_ARENA, 'Retained arena differs from the map')
    require(0x88A65BF8 + 0x1FFFFFC <= MODULE, 'Reservation intersects retained allocator arena')


def check_os_facts():
    """UNINSTALL's stock os.ldr identity in the image (target/menu/usb_menu.hpp) is the base's size and SHA-256."""
    facts, header = stock_facts.load()['os'][stock_facts.BASE], target_source('usb_menu.hpp')
    size = re.search(r'stock_os_bytes = (\d+)u;', header)
    digest = re.search(r'stock_os_sha256\[32\] = \{([^}]*)\}', header)
    require(size and digest, 'usb_menu.hpp stock os.ldr identity not found')
    require(
        int(size.group(1)) == facts['bytes']
        and bytes(int(b, 16) for b in digest.group(1).split(',')).hex() == facts['sha256'],
        'usb_menu.hpp stock os.ldr identity differs from pins/stock_facts.json',
    )


def source_hashes():
    return {name: sha256_hex((SOURCE / name).read_bytes()) for name in own_sources()}


def descriptor_words():
    """The cold descriptor (target/boot/cold.hpp): magic, version, payload size (0: no embedded OS), the level of the
    start without a restart, stock helper CRCs (stock_facts)."""
    return [0x584C4348, 1, 0, WARM_LEVEL, *stock_facts.helper_crcs()]


def check_boot_zero(section, symbols):
    """Both processors clear this range before use. Only initialized zero words outside the file may go there."""
    start, size = section['address'], section['size']
    end = start + size
    require(section['type'] == 1 and section['flags'] == 3, 'Expected writable boot data')
    require(
        BOOT_ZERO_REGION[0] <= start <= end <= BOOT_ZERO_REGION[1] and size > 0 and not (start | end) & 3,
        'Bad boot zero range',
    )
    require(
        start == symbols['__boot_zero_start']['value'] and end == symbols['__boot_zero_end']['value'],
        'Boot zero symbols differ',
    )
    require(section['data'] == bytes(size), 'Nonzero initializer omitted from boot image')


def check_boot_heads(module, symbols):
    """The rows cold_run writes right after the clearing (native/boot_zero.hpp): {address, two words} each. Each lies
    in .boot_zero, has something to write, and no two write the same word."""
    start, end = (symbols[name]['value'] - MODULE for name in ('__boot_heads_start', '__boot_heads_end'))
    zero, zero_end = (symbols[name]['value'] for name in ('__boot_zero_start', '__boot_zero_end'))
    require(0 <= start < end <= len(module) and not start & 3 and not (end - start) % 12, 'Bad boot head table')
    rows = sorted(struct.iter_unpack('<3I', module[start:end]))
    require(all(zero <= at <= zero_end - 8 and not at & 3 and first for at, first, _ in rows), 'Bad boot head')
    require(all(b[0] - a[0] >= 8 for a, b in itertools.pairwise(rows)), 'Boot heads overlap')


def verify_elf(out):
    sections, symbols = elf32((out / 'module.elf').read_bytes())
    module = (out / 'module.bin').read_bytes()
    require(not sections.get('.bss', {}).get('size', 0), 'Uninitialized target BSS')
    check_boot_zero(sections.pop('.boot_zero'), symbols)
    initialized = [s for s in sections.values() if s['flags'] & 2 and s['type'] != 8 and s['size']]
    require(
        all(
            name in ('.text', '.rodata', '.data') or not section['flags'] & 2 or not section['size']
            for name, section in sections.items()
        ),
        'Unexpected allocated section',
    )
    require(initialized and min(s['address'] for s in initialized) == MODULE, 'ELF base differs')
    require(MODULE + len(module) <= WIDE_STACK, 'Module exceeds reservation')
    expected = bytearray(len(module))
    for section in initialized:
        at = section['address'] - MODULE
        require(0 <= at and at + section['size'] <= len(module), 'ELF section outside binary')
        expected[at : at + section['size']] = section['data']
    require(bytes(expected) == module, 'ELF reconstruction differs')
    require(symbols['xy_forever_cold_entry']['value'] == MODULE, 'ELF entry differs')
    check_boot_heads(module, symbols)
    return module, symbols


def check_hand_over(raw, symbols):
    """The stub of the start without a restart: it fits its place, and it alone goes where HAND_OVER_TARGETS says."""
    size = symbols['xyf_hand_over_stub_end']['value'] - symbols['xyf_hand_over_stub']['value']
    require(0 < size <= 0x400, 'The hand-over stub exceeds its place')
    require(symbols['xyf_hand_over_stub']['value'] % 32 == 0, 'The hand-over stub is not aligned')
    for address, name in HAND_OVER_TARGETS.items():
        users = set(raw.loaders.get(int(address, 16), ()))
        require(name in users, 'The hand-over stub lacks its jump to ' + address)
        if address == '04000008':
            require(users == {name}, "The boot ROM's loader reached outside the stub: " + ', '.join(sorted(users)))


def verify(out, boot):
    """Re-check a build; boot: the stock bootloader's bytes, or None."""
    check_boot_reservations(boot)
    check_os_facts()
    manifest = json.loads((out / 'manifest.json').read_text())
    mode = manifest.get('mode')
    require(mode in MODES, 'Unknown build mode')
    cold_stack = [hex(WIDE_STACK), hex(WIDE_STACK_END)]
    require(manifest.get('cold_stack', cold_stack) == cold_stack, 'Manifest stack layout differs')
    schema = manifest.get('schema')
    require(
        schema == MANIFEST_SCHEMA,
        'Manifest schema %s, this builder reads %d: %s'
        % (
            schema,
            MANIFEST_SCHEMA,
            'update this checkout' if isinstance(schema, int) and schema > MANIFEST_SCHEMA else 'rebuild it',
        ),
    )
    require(manifest.get('version') == release.VERSION, 'Manifest release version differs')
    require(manifest.get('image') == image_name(manifest['candidate_sha256']), 'Manifest image name differs')
    require(manifest['source_sha256'] == source_hashes(), 'Source changed since build')
    compiler, _ = toolchain()
    require(manifest['tool_sha256'] == compiler['checked'], 'Tool identities changed')
    for name, digest in manifest['artifact_sha256'].items():
        require(sha256_hex((out / name).read_bytes()) == digest, 'Artifact changed: ' + name)
    module, symbols = verify_elf(out)

    def has(text):
        """Whether any linked symbol's (mangled) name contains text."""
        return any(text in name for name in symbols)

    raw = ModuleListing((out / 'module.asm').read_text())
    listing = raw.text.lower()
    check_smmr_reads(out)  # anomaly 19000058
    for address in WRITE_ENTRIES:
        require(address == STATE_WRITE_ENTRY or address not in raw.loaders, 'Module references a write entry')
    check_write_spans(boot)
    check_state_write(raw, STATE_WRITE_ENTRY)
    targets = call_targets(listing)
    remote_calls = SERVER_CALLS | A_MARKER_CALLS
    allowed_targets = (
        {'040201c4', '88a346a6', '88a3477a', 'indirect'}
        | KEY_UI_CALLS
        | BATTERY_L1_CALLS
        | PEER_CALLS
        | STORAGE_CALLS
        | remote_calls
        | A_RENAME_CALLS
        | A_FIND_CALLS
        | A_FAT_CALLS
        | USB_CALLS
        | FILE_CLIENT_CALLS
        | MTP_CALLS
        | OTP_CALLS
        | {'%08x' % STATE_WRITE_ENTRY, HARDLINK_CREATOR, 'stage2-enter'}
    )
    require(stage2_enter_sites(listing) == 1 and STAGE2_ENTER in symbols, 'Stage-2 trampoline must exist exactly once')
    require(
        not (targets & FORBIDDEN_TARGETS) and not any('=0x%s' % t in listing for t in FORBIDDEN_TARGETS),
        'Module reaches a forbidden SPI-flash/metadata/updater/companion/.tfw/OTP entry',
    )
    rom = {t for t in targets if re.fullmatch(r'[0-9a-f]{8}', t) and BOOT_ROM[0] <= int(t, 16) < BOOT_ROM[1]}
    rom |= raw.rom_references()
    check_hand_over(raw, symbols)
    status = mode == EMMC_STATUS_MODE
    require(has('emmc_status5query') == status and has('emmc_confirm') == status, 'Wrong CMD13 linkage')
    emmc = mode == EMMC_PROBE_MODE
    require(has('emmc_probe7observe') == emmc and has('emmc_snapshot') == emmc, 'Wrong eMMC observation linkage')
    require(not has('ble_flush') and not has('emmc_transport_mock'), 'Unqualified eMMC command transport linked')
    require('XYF_EMMC_OFFLINE_TEST' not in ' '.join(manifest.get('compiler_flags', ())), 'Offline eMMC mock enabled')
    check_emmc(raw, symbols, module, MODULE, emmc, status)
    probe = mode == BLE_PROBE_MODE
    sender = mode in BLE_SENDER_IN
    require(has('ble_uart') == (probe or sender), 'Wrong Bluetooth diagnostic linkage')
    require(not has('xyf_core3ble3run'), 'Bluetooth writer linked')
    require(has('ble_journal') == sender and has('ble_sender') == sender, 'Wrong Bluetooth sender linkage')
    require(has('xyf_core3ble7release') == sender, 'Wrong Bluetooth staging linkage')
    require(has('xyf_core3ble6encode') == (probe or sender), 'Wrong Bluetooth wire linkage')
    if probe or sender:
        check_spans(boot, parse_spans(target_source('ble_uart.cpp'), 7, 'Bluetooth UART'), 'Bluetooth UART')
        require(BLE_UART_CALLS <= targets, 'Incomplete Bluetooth serial binding')
        in_uart = BLE_UART_CALLS - {BLE_SEND} if sender else BLE_UART_CALLS
        check_scoped_calls(raw, in_uart, 'ble_uart', ('ble_uart',), 'Bluetooth UART')
        allowed_targets |= BLE_UART_CALLS
    else:
        require(not targets & BLE_UART_CALLS, 'Bluetooth UART outside diagnostic')
    if sender:
        on = mode == 'xyf-product'
        boot_zero = tuple(symbols[name]['value'] for name in ('__boot_zero_start', '__boot_zero_end'))
        check_sender(raw, symbols, MODULE, MODULE + len(module), call_targets, on, boot_zero)
        check_releases(module, symbols, MODULE)
    allowed_targets |= set(HAND_OVER_TARGETS)
    rom.discard('04000008')  # its stub alone
    require(
        rom <= ROM_TARGETS and not rom & FORBIDDEN_TARGETS,
        'Module uses a boot-ROM entry outside 040201c4/04000048/04000054: ' + ', '.join(sorted(rom - ROM_TARGETS)),
    )
    check_otp_rules(raw, symbols)
    sections = elf32((out / 'module.elf').read_bytes())[0]
    check_otp_data(sections, symbols)
    check_packed_otp_data(sections, symbols)
    require(OTP_CALLS <= targets, 'tfw.check lacks its ROM OTP calls')
    for needed in ('tfw_check5check', 'verify_header', 'otp_keys10public_key', 'otp_keys7aes_key'):
        require(has(needed), 'tfw.check lacks ' + needed)
    # Direct calls between module functions (e.g. a stored callback) are internal.
    targets = {t for t in targets if not (re.fullmatch(r'[0-9a-f]{8}', t) and MODULE <= int(t, 16) < WIDE_STACK)}
    allowed_targets |= check_mtp_usb(boot, targets)
    # 188: the composite, its kick calls present.
    require(has('mtp_usb'), 'MTP USB driver missing')
    require(has('frame_log_mark') == (mode in FRAMES_IN), 'Frame log linked outside ' + ', '.join(FRAMES_IN))
    require(has('signal_pass') == (mode == SIGNAL_MODE), 'Signal test linked outside ' + SIGNAL_MODE)
    require(
        has('uninstall_rehearsal') == (mode in REHEARSAL_IN),
        'Uninstall rehearsal linked outside ' + ', '.join(REHEARSAL_IN),
    )
    require(
        has('hand_over_fault') == (mode == HAND_OVER_FAULTS_MODE),
        'Hand-over failure test linked outside ' + HAND_OVER_FAULTS_MODE,
    )
    trigger = mode == CRASH_TRIGGER_MODE
    require(
        has('crash_command') == trigger and has('xyf_crash_fault') == trigger and has('crash_fault') == trigger,
        'Crash trigger linked outside ' + CRASH_TRIGGER_MODE,
    )
    require(
        MTP_USB_CALLS | MTP_USB_KICK_CALLS <= targets,
        'MTP USB build lacks its stock calls: ' + ', '.join(sorted((MTP_USB_CALLS | MTP_USB_KICK_CALLS) - targets)),
    )
    for needed in (
        'usb_begin',
        'composite_turn',
        'probe_spans',
        'mtp_usb5begin',
        'mtp_usb5leave',
        'serial_write',
    ):
        require(has(needed), 'MTP USB build lacks ' + needed)
    require(
        targets <= allowed_targets, 'Module calls unexpected targets: ' + ', '.join(sorted(targets - allowed_targets))
    )
    check_key_ui_spans(boot)
    require(has('xy_forever_key_ui'), 'Key UI hook missing')
    require(KEY_UI_CALLS <= targets, 'Key UI lacks expected stock calls')
    require(BATTERY_L1_CALLS <= targets, 'Battery lacks its stock send')
    check_scoped_calls(raw, BATTERY_L1_CALLS, 'battery', ('battery',), 'Battery message')
    # The stock text console (replaced by the XY Forever UI) is not an allowed target.
    require(not {'889eeab2', '889eea28'} & targets, 'XY Forever UI still calls the stock console')
    require(not has('peer_probe'), 'Menu link links the peer probe')
    require(has('xyf3gfx') or has('xyf2ui'), 'XY Forever UI missing')
    require(has('xyf4menu3key'), 'XY Forever menu model missing')
    # No b call of the stock posix client (their RPC waits without a bound); a keeps three.
    require(
        not targets & (REMOVED_CLIENT_CALLS - A_MARKER_CALLS),
        'Module calls a removed stock file-client entry: ' + ', '.join(sorted(targets & REMOVED_CLIENT_CALLS)),
    )
    check_scoped_calls(raw, A_MARKER_CALLS - SERVER_CALLS, '14storage_server6a_side', A_MARKER_CALLERS, 'Marker check')
    check_scoped_calls(raw, {'889f285a'}, '14storage_server6a_side', A_MARKER_CALLERS, 'Leftover close')
    check_scoped_calls(raw, A_RENAME_CALLS, '14storage_server6a_side', ('14storage_server',), 'Rename')
    check_scoped_calls(raw, A_FAT_CALLS, '14storage_server6a_side', A_FAT_CALLERS, 'FAT sector')
    check_scoped_calls(raw, A_OBJECT_CALLS, '14storage_server6a_side', A_OBJECT_CALLERS, 'Blob object')
    if A_OBJECT_CALLS & targets:
        check_spans(boot, mtp_spans(), 'Blob object', A_OBJECT_CALLS)
    check_fat_spans(boot)
    linked = A_FAT_CALLS & targets
    require(linked == A_FAT_CALLS, 'FAT sector calls differ from the build: ' + ', '.join(sorted(linked)))
    check_hardlink_scope(raw, has)
    check_scoped_calls(
        raw, A_FIND_CALLS, '14storage_server6a_side', (*A_FIND_CALLERS, 'hardlink_lookup'), 'Final-link lookup'
    )
    check_scoped_calls(
        raw, {HARDLINK_CREATOR}, '14storage_server6a_side', ('hardlink_create_alias',), 'Hardlink creator'
    )
    creator_tables = parse_spans(target_source('managed_blob_link.hpp'), 6, 'Hardlink dispatch')
    check_spans(boot, creator_tables, 'Hardlink dispatch', {HARDLINK_CREATOR}, mtp_spans())
    check_scoped_calls(raw, FILE_CLIENT_CALLS, '11file_client', ('11file_client',), 'File client')
    check_client_spans(boot)
    require(
        FILE_CLIENT_CALLS <= targets,
        'File client lacks its stock builders: ' + ', '.join(sorted(FILE_CLIENT_CALLS - targets)),
    )
    for needed in ('file_client9read_file', 'file_client7release', 'file_client8identity'):
        require(has(needed), 'File client lacks ' + needed)
    check_construct_spans(boot)
    check_server_spans(boot)
    require(remote_calls <= targets, 'Remote read lacks its stock calls: ' + ', '.join(sorted(remote_calls - targets)))
    require(A_FIND_CALLS <= targets, 'Final-link guard lacks its stock lookup')
    for needed in (
        'begin_fresh',
        'construct_fresh',
        'storage_server7install',
        'Stock121PeerSession5serve',
        'Stock121PeerSession5reply',
    ):
        require(has(needed), 'Remote read lacks ' + needed)
    for banned in LEGACY_STORAGE_SYMBOLS:
        require(not has(banned), 'Module links ' + banned)
    require(has('usb_menu'), 'USB service missing')
    check_usb_spans(boot)
    require(USB_CALLS <= targets, 'USB service lacks its stock calls: ' + ', '.join(sorted(USB_CALLS - targets)))
    name = mode[len('xyf-') :]
    hello = usb_proto.hello_text(release.VERSION, None, name, ()).encode('ascii')
    require(
        len(hello) <= usb_proto.ids.MAX_HELLO and module.count(hello + b'\0') == 1,
        'USB service hello text differs from the protocol spec',
    )
    # One file engine replaced the read, file-write and MTP allowlists on a.
    for banned in (
        'decide_mtp',
        'decide_write',
        'serve_mtp',
        'run_mtp',
        'open_mtp',
        'close_mtp',
        'mtp_identity',
        'mtp_protected_path',
        'valid_mtp_path',
        'mtp_boot_layer',
        'serve_write',
        'open_fw',
        'close_fw',
    ):
        require(not has(banned), 'Module links the replaced storage mode ' + banned)
    require(not has('serve_only'), 'MTP serve-only loop linked (removed with --xyf-mtp)')
    check_mtp_spans(boot)
    require('889f6dca' in targets, "File write lacks a's write executor")
    for needed in (
        'engine_identity',
        'decide_request',
        'valid_write_path',
        'file_client10write_file',
        'close_write_window',
        'write_identity',
    ):
        require(has(needed), 'File write lacks ' + needed)
    require(MTP_CALLS <= targets, 'MTP mode lacks its stock calls: ' + ', '.join(sorted(MTP_CALLS - targets)))
    require(has('decide_engine'), 'MTP mode lacks decide_engine')
    check_peer_spans(boot)
    require(
        {'889f4e82', '11a0060c', '889f65a4', '889f562e', '889f5e38'} <= targets, 'Peer link lacks expected stock calls'
    )
    require(has('xy_forever_file_boot'), 'File boot hook missing')
    for needed in (
        'begin_fresh',
        'construct_fresh',
        'direct_open',
        'direct_read',
        'Stock121PeerSession12freeze_image',
        'Stock121PeerSession5admit',
        'Stock121PeerSession5stage',
        'Stock121PeerSession11freeze_blob',
        'Stock121PeerSession8transfer',
        'Stock121PeerSession6refuse',
        'xyf_boot4tick',
        'xy_forever_key_ui',
        'xyf7catalog6decode',
        'xyf7catalog6encode',
        'scan_direct',
    ):
        require(has(needed), 'File boot lacks ' + needed)
    require({'889f963e', '889fb928', '889fbfe6'} <= targets, 'File boot lacks its stock storage calls')
    # B's USB service loads stage 2 (ABI 3); no other loader is linked.
    stage2_info = check_stage2_image(out)
    for needed in ('stage2_load', 'prepare_code', 'stage26accept', 's2_now', 's2_trace', 's2_reply'):
        require(has(needed), 'Stage 2 path lacks ' + needed)
    for banned in ('a_serve_stage2', 'b_load_stage2', 'run_stage2', 'stage26decide', 'stage28classify'):
        require(not has(banned), 'Product links a retired stage-2 path ' + banned)
    require(
        stage2_info['abi'] == S2.ABI_SERVICE
        and stage2_info['version'] == STAGE2_SERVICE_VERSION
        and stage2_info['min_stage1'] == STAGE2_SERVICE_MIN_STAGE1 <= release.code(),
        'Stage-2 image ABI, version or min_stage1 differs from this stage 1',
    )
    require(
        not any(
            lo < STAGE2_WINDOW[1] and STAGE2_WINDOW[0] < hi
            for lo, hi, _ in Firmware((out / 'candidate.ldr').read_bytes()).segments
        ),
        'Outer image loads into the stage-2 window',
    )
    entry_asm = raw.text.partition('xy_forever_cold_run')[0]
    require(
        re.search(
            r'\bP0\.H = 0x%x;.*\n[^\n]*\bP0\.L = 0x%x;' % (WIDE_STACK_END >> 16, WIDE_STACK_END & 0xFFFF), entry_asm
        )
        is not None,
        'Cold entry stack top differs from the layout',
    )
    descriptor = struct.pack('<7I', *descriptor_words())
    offset = symbols['xy_forever_cold_descriptor']['value'] - MODULE
    require(module[offset : offset + len(descriptor)] == descriptor, 'Cold descriptor differs')
    candidate = (out / 'candidate.ldr').read_bytes()
    require(sha256_hex(candidate) == manifest['candidate_sha256'], 'Candidate hash differs')
    outer_checks = verify_outer(candidate, module, MODULE)
    return dict(
        passed=True,
        outer=outer_checks,
        hardware_tested=False,
        stage2=stage2_info,
        cold_stack_bytes=0x4000,
        mode=mode,
    )


def build(out, boot, mode):
    """Build a mode into out; boot: the stock bootloader's bytes, or None."""
    require(mode in MODES, 'Unknown build mode')
    check_boot_reservations(boot)
    check_os_facts()
    check_key_ui_spans(boot)
    check_peer_spans(boot)
    require(not out.exists(), 'Use a fresh output directory')
    compiler, tools = toolchain()
    hashes = source_hashes()
    out.mkdir(parents=True)
    jobs = start_jobs(out, compiler, tools, mode)
    compile_module(jobs, mode)
    compile_descriptor(jobs)
    jobs.assembly('entry', SOURCE / 'target/boot/storage_probe_entry.s')
    if mode == EMMC_PROBE_MODE:
        jobs.cpp('emmc_probe', SOURCE / 'target/link/emmc_probe.cpp')
    if mode == EMMC_STATUS_MODE:
        jobs.cpp('emmc_status', SOURCE / 'target/link/emmc_status.cpp')
    if mode == BLE_PROBE_MODE:
        jobs.cpp('ble_uart', SOURCE / 'target/ui/ble_uart.cpp')
        jobs.cpp('ble_wire', SOURCE / 'native/ble_wire.cpp')
    if mode in BLE_SENDER_IN:
        for name, source in zip(
            BLE_SENDER_OBJECTS,
            (
                'native/ble_image',
                'native/ble_wire',
                'target/ui/ble_uart',
                'target/link/ble_journal',
                'target/ui/ble_sender',
            ),
        ):
            # Without jump tables the audit can follow every path to the serial send.
            jobs.cpp(name, SOURCE / (source + '.cpp'), ('-fno-jump-tables',))
    jobs.link('module', MODULE, WIDE_STACK, 'xy_forever_cold_entry', module_objects(mode), boot_zero=BOOT_ZERO_REGION)
    module, _ = verify_elf(out)
    build_stage2(jobs)
    candidate = package(module, MODULE)
    verify_outer(candidate, module, MODULE)
    (out / 'candidate.ldr').write_bytes(candidate)
    jobs.shutdown()
    require(source_hashes() == hashes, 'Sources changed during build')
    (out / 'commands.json').write_text(json.dumps(jobs.commands, indent=2) + '\n')
    manifest = build_manifest(out, mode, jobs, hashes, candidate, module)
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    result = verify(out, boot)
    (out / 'verification.json').write_text(json.dumps(result, indent=2) + '\n')
    return manifest


def start_jobs(out, compiler, tools, mode):
    """The core objects compiled, and the runner for the rest with the mode's compiler flags."""
    commands = []
    flags = compile_core(out, compiler, tools, commands, ('ldr', 'memory'))
    flags = [*flags, *DISPLAY_DEFINES]
    if mode in FRAMES_IN:
        flags = [*flags, *(SIGNAL_DEFINES if mode == SIGNAL_MODE else FRAMES_DEFINES)]
    if mode in REHEARSAL_IN:
        flags = [*flags, *REHEARSAL_DEFINES]
    if mode in BLE_SENDER_IN:
        flags = [*flags, '-DXYF_BLE_SENDER=1', '-DXYF_BLE_PAGE=1']
    if mode == 'xyf-product':
        flags = [*flags, '-DXYF_BLE_WRITER=1']
    if mode == EMMC_PROBE_MODE:
        flags = [*flags, '-DXYF_EMMC_PROBE=1']
    if mode == EMMC_STATUS_MODE:
        flags = [*flags, '-DXYF_EMMC_STATUS=1']
    if mode == BLE_PROBE_MODE:
        flags = [*flags, '-DXYF_BLE_PROBE=1']
    if mode == HAND_OVER_FAULTS_MODE:
        flags = [*flags, *HAND_OVER_FAULTS_DEFINES]
    return Jobs(out, compiler, tools, commands, flags)


# The cold module's own modules (target/), compiled last with the USB service's hello and test defines (core_defines).
CORE_MODULES = (
    'cold_storage',
    'cold_heap',
    'copy',
    'decimal',
    'content',
    'blob',
    'pack_plan',
    'replace',
    'changes',
    'span_check',
    'retained_lookup',
    'key_ui',
    'knob_input',
    'battery',
    'boot_services',
    'storage_server',
    'file_engine',
    *USB_MENU_MODULES,
    'file_client',
    'file_boot',
    'menu_link',
    'peer_services',
)


def core_defines(name, mode):
    return (hello_defines(mode) + MTP_USB_DEFINES if name in USB_MENU_MODULES else ()) + (
        CRASH_TRIGGER_DEFINES if mode == CRASH_TRIGGER_MODE and name in (*USB_MENU_MODULES, 'key_ui') else ()
    )


def compile_module(jobs, mode):
    """Every source of the cold module but its descriptor and entry, in the order commands.json records."""
    cpp = jobs.cpp
    cpp('gfx', SOURCE / 'target/ui/gfx.cpp')
    for name in ('pages', 'frame', 'menu', 'menu_view', 'tutorial', 'tutorial_view', 'catalog'):
        cpp(name, target_file(SOURCE, name + '.cpp'))  # 188: the marks come in Chrome (no define)
    cpp('crc32', SOURCE / 'target/platform/crc32.cpp')  # cold admission uses CRC in every mode
    jobs.assembly('crc32_blackfin', SOURCE / 'target/platform/crc32_blackfin.s')
    # FatFs over /fat32's sectors (A); its statics in .data and .boot_zero (no implicit BSS); every call
    # direct (the call audit resolves them)
    cpp('fat_volume', SOURCE / 'native/fat_volume.cpp', ('-fno-zero-initialized-in-bss', '-fno-function-cse'))
    for name in USB_STORAGE_MODULES:
        cpp(name, target_file(SOURCE, name + '.cpp'))
    cpp('stage2', SOURCE / 'target/boot/stage2.cpp')
    jobs.assembly('stage2_enter', SOURCE / 'target/boot/stage2_enter.s')
    for name in ('library', 'package_record'):
        cpp(name, target_file(SOURCE, name + '.cpp'))
    for name in JSON_MODULES:
        cpp(name, SOURCE / ('native/' + name + '.cpp'))
    cpp('peer_boot', SOURCE / 'native/peer_boot.cpp')
    compile_tfw(cpp, SOURCE)
    for name in PACK_MODULES:  # -O2 as their host-proven freestanding compile: -Os calls libgcc
        cpp(name, SOURCE / ('native/' + name + '.cpp'), ('-O2',))
    for name in MENU_STATE_MODULES:
        cpp(name, target_file(SOURCE, name + '.cpp'))
    cpp('text', SOURCE / 'native/text.cpp')
    cpp('work', SOURCE / 'native/work.cpp')
    cpp('hash', SOURCE / 'native/hash.cpp')
    cpp('packet_engine', SOURCE / 'target/platform/packet_engine.cpp')  # hash's and aes's hardware
    cpp('inflate', SOURCE / 'native/inflate.cpp')  # zip::crc32_update for peer_boot
    jobs.assembly('inflate_blackfin', SOURCE / 'native/inflate_blackfin.s')
    for name in CORE_MODULES:
        cpp(name, target_file(SOURCE, name + '.cpp'), core_defines(name, mode))
    # the driver, its stock binding (kicks on)
    for name in ('mtp_usb', 'mtp_usb_stock'):
        cpp(name, target_file(SOURCE, name + '.cpp'), MTP_USB_DEFINES + ('-fno-zero-initialized-in-bss',))  # no BSS
    # The MTP session (target/usb/mtp_session) over the responder (native/mtp_responder)
    cpp(
        'mtp_session',
        SOURCE / 'target/usb/mtp_session.cpp',
        ('-fno-zero-initialized-in-bss', '-fno-function-cse'),
    )
    cpp(
        'mtp_responder',
        SOURCE / 'native/mtp_responder.cpp',
        ('-fno-optimize-sibling-calls', '-fno-zero-initialized-in-bss'),
    )
    cpp('cold', SOURCE / 'target/boot/cold.cpp')
    cpp('hand_over', SOURCE / 'target/boot/hand_over.cpp')
    jobs.assembly('hand_over_stub', SOURCE / 'target/boot/hand_over_stub.s')


def compile_descriptor(jobs):
    """The generated descriptor.cpp: the cold descriptor."""
    descriptor = jobs.out / 'descriptor.cpp'
    values = descriptor_words()
    descriptor.write_text(
        '#include "boot/cold.hpp"\nextern "C" const xy_forever::cold::Descriptor '
        'xy_forever_cold_descriptor = {' + ','.join(hex(v) + 'u' for v in values) + '};\n'
    )
    jobs.cpp('descriptor', descriptor)


# The objects linked into the cold module, in link order.
MODULE_OBJECTS = (
    'entry',
    'cold',
    'descriptor',
    'ldr',
    'memory',
    'text',
    'work',
    'cold_storage',
    'cold_heap',
    'copy',
    'decimal',
    'content',
    'blob',
    'pack_plan',
    'replace',
    'changes',
    'span_check',
    'retained_lookup',
    'key_ui',
    'knob_input',
    'battery',
    'gfx',
    'pages',
    'frame',
    'menu',
    'menu_view',
    'tutorial',
    'tutorial_view',
    'catalog',
    'store',
    'boot_services',
    'storage_server',
    'file_engine',
    'fat_volume',
    *USB_MENU_MODULES,
    'file_client',
    'crc32',
    *(name for name in USB_STORAGE_MODULES if name != 'store'),
    'stage2',
    'stage2_enter',
    'library',
    'package_record',
    *JSON_MODULES,
    'crc32_blackfin',
    'file_boot',
    'menu_link',
    'peer_services',
    'peer_boot',
    'hash',
    'packet_engine',
    'inflate',
    'inflate_blackfin',
    *TFW_TARGET_MODULES,
    *TFW_CHECK_MODULES,
    *PACK_MODULES,
    *MENU_STATE_MODULES,
    'mtp_usb',
    'mtp_usb_stock',
    'mtp_session',
    'mtp_responder',
    'hand_over',
    'hand_over_stub',
)


def module_objects(mode):
    if mode == EMMC_PROBE_MODE:
        return (*MODULE_OBJECTS, 'emmc_probe')
    if mode == EMMC_STATUS_MODE:
        return (*MODULE_OBJECTS, 'emmc_status')
    if mode in BLE_SENDER_IN:
        return (*MODULE_OBJECTS, *BLE_SENDER_OBJECTS)
    return MODULE_OBJECTS + (BLE_PROBE_OBJECTS if mode == BLE_PROBE_MODE else ())


def build_stage2(jobs):
    """The product's stage 2 (ABI 3): a freestanding image at the window start, packed as main.xys2 (device path
    /yaffs2/xy-forever/stage2/main.xys2) for this stage 1."""
    out = jobs.out
    jobs.cpp('stage2_main', SOURCE / 'target/boot/stage2_main.cpp')
    jobs.link('stage2', STAGE2_WINDOW[0], STAGE2_WINDOW[1], 'xyf_stage2_main', ('stage2_main',))
    image = (out / 'stage2.bin').read_bytes()
    (out / 'main.xys2').write_bytes(
        S2.pack(
            image,
            STAGE2_WINDOW[0],
            STAGE2_WINDOW[0],
            version=STAGE2_SERVICE_VERSION,
            build_id='product-' + release.VERSION,
            min_stage1=STAGE2_SERVICE_MIN_STAGE1,
            abi=S2.ABI_SERVICE,
        )
    )
    check_stage2_image(out)


def build_manifest(out, mode, jobs, hashes, candidate, module):
    artifacts = {p.name: sha256_hex(p.read_bytes()) for p in out.iterdir() if p.is_file()}
    return dict(
        schema=MANIFEST_SCHEMA,
        version=release.VERSION,
        image=image_name(sha256_hex(candidate)),
        installable=False,
        mode=mode,
        hardware_tested=False,
        candidate_sha256=sha256_hex(candidate),
        candidate_bytes=len(candidate),
        module_bytes=len(module),
        stock_sha256=stock_facts.load()['os'][stock_facts.BASE]['sha256'],  # the base (equal when the files are read)
        bootloader_reference_sha256=stock_facts.load()['bootloader'][stock_facts.BASE]['sha256'],
        source_sha256=hashes,
        tool_sha256=jobs.compiler['checked'],
        artifact_sha256=artifacts,
        toolchain_root=str(jobs.compiler['root']),
        compiler_flags=jobs.flags,
        native_linked_objects=module_objects(mode),
        cold_stack=[hex(WIDE_STACK), hex(WIDE_STACK_END)],
        limits=[
            'Not hardware-qualified by building: install over USB only after --verify and the test suite',
            'No companion or SPI programming',
        ],
    )


def main():
    parser = argparse.ArgumentParser(
        prog='uv run xyf-build', description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument('--out', required=True, type=private_output)
    parser.add_argument('--stock', type=private_output, default=STOCK_121 / 'os.ldr')
    parser.add_argument('--bootloader', type=private_output, default=STOCK_121 / 'bootloader.ldr')
    parser.add_argument(
        '--verify', action='store_true', help='Verify an existing build directory (mode from its manifest)'
    )
    modes = parser.add_mutually_exclusive_group()
    parser.set_defaults(mode=None)
    modes.add_argument(
        '--xyf-product',
        dest='mode',
        action='store_const',
        const='xyf-product',
        help='The XY Forever product: USB service, menu, file/library boot (wide layout)',
    )
    modes.add_argument(
        '--xyf-frames',
        dest='mode',
        action='store_const',
        const=FRAMES_MODE,
        help='Measuring build: the product plus the frame log (xyf-host frames, scripts/device/paces.py); never the product',
    )
    modes.add_argument(
        '--xyf-signal',
        dest='mode',
        action='store_const',
        const=SIGNAL_MODE,
        help="Device test: the measuring build plus the test of the display's refresh signal; never the product",
    )
    modes.add_argument(
        '--xyf-uninstall-rehearsal',
        dest='mode',
        action='store_const',
        const=REHEARSAL_MODE,
        help='Uninstall rehearsal: the product whose uninstall skips the stock boot write; never the product',
    )
    modes.add_argument(
        '--xyf-crash-trigger',
        dest='mode',
        action='store_const',
        const=CRASH_TRIGGER_MODE,
        help='Device test: the product plus diag.crash, a fault on purpose; never the product',
    )
    modes.add_argument(
        '--xyf-hand-over-faults',
        dest='mode',
        action='store_const',
        const=HAND_OVER_FAULTS_MODE,
        help='Device test: the product plus diag.hand_over_fault, a step of the start without a restart that fails; never the product',
    )
    modes.add_argument(
        '--xyf-ble-probe',
        dest='mode',
        action='store_const',
        const=BLE_PROBE_MODE,
        help='Supervised Bluetooth mode check on PLAY + SHIFT at power-on, no writer',
    )
    modes.add_argument(
        '--xyf-ble-sender',
        dest='mode',
        action='store_const',
        const=BLE_SENDER_MODE,
        help="Device test: the product's Bluetooth update with sending off, it stops before the erase",
    )
    modes.add_argument(
        '--xyf-emmc-probe',
        dest='mode',
        action='store_const',
        const=EMMC_PROBE_MODE,
        help='Passive eMMC snapshot on PLAY + STOP at startup, no card commands or Bluetooth interface',
    )
    modes.add_argument(
        '--xyf-emmc-status',
        dest='mode',
        action='store_const',
        const=EMMC_STATUS_MODE,
        help='Isolated diagnostic: physical startup chord and confirmation for one CMD13, no flush or Bluetooth',
    )
    args = parser.parse_args()
    require(args.verify or args.mode, 'Choose a build mode (normally --xyf-product)')
    # The stock pair is optional for the product (stock_facts.py): present, every fact is recomputed from it first and
    # the checks that read it run; absent, they are skipped.
    present = [path.is_file() for path in (args.stock, args.bootloader)]
    require(all(present) or not any(present), 'Only one of the stock pair is present: give both or neither')
    stock, boot = (args.stock.read_bytes(), args.bootloader.read_bytes()) if all(present) else (None, None)
    if stock is not None:
        stock_facts.recompute(stock_facts.load(), stock, boot)
    result = verify(args.out, boot) if args.verify else build(args.out, boot, args.mode)
    print(
        json.dumps(
            {
                k: v
                for k, v in result.items()
                if k in ('passed', 'candidate_sha256', 'candidate_bytes', 'module_bytes', 'stage2', 'fits')
            },
            indent=2,
        )
    )


if __name__ == '__main__':
    main()
