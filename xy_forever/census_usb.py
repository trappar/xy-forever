"""Decode the XY Forever USB service's result block (target/menu/usb_service.hpp Result: magic USB1), in a census
file and in diag.status replies (re-exported by census.py). Offline only."""

import struct


def _names():
    from .census import _peer_name, state_write_summary  # census.py imports this module

    return _peer_name, state_write_summary


# XY Forever USB service (target/menu/usb_service.hpp Result): USB1 block, version 8, 76 words.
USB_SERVICE_MAGIC = 0x31425355
USB_SERVICE_FIELDS = (
    'magic version role present identity exit configured_ms hello_at_ms frames bad_crc dropped '
    'replies write_errors reads read_bytes last_type last_status put_size put_received put_crc '
    'put_ok install_status install_written install_ms verify_partition verify_sectors '
    'verify_mismatch capacity heap_before heap_after start_cycles end_ms a_identity '
    'a_install_enabled a_selects a_trims a_reads a_writes a_refused a_selected a_last_refused '
    'a_reboot stack_used a_state_write rx_events rx_bytes stock_callback'
).split()
# usb_service.hpp Stage2Word / Stage2Status: the stage-2 load record.
USB_STAGE2_FIELDS = 'status detail version bytes load_ms trace_code trace_value reads'.split()
USB_STAGE2_STATUS = 'none loaded missing link read check copy init hook'.split()
# #107: the build identity; #314: replies that could not be written into the CDC; #349: the reboot marker this start
# found and what its greet flag said (usb_service.hpp Greet).
USB_IDENTITY_FIELDS = 'release image state ms kcycles'.split()
USB_IMAGE_STATES = 'none hashing known unknown'.split()
USB_REPLY_FIELDS = 'outages out_since_ms longest_ms'.split()
USB_GREET = 'none unset set refused'.split()
# Test 034: install log forwarding; Test 038: presence.
USB_SERVICE_TAIL_FIELDS = (
    'log_lines log_sent log_skipped log_level_before log_sink_before install_step install_step_ms session_cap '
    'power_status boot_reason crash_restarts'
).split()
USB_SERVICE_WORDS = len(USB_SERVICE_FIELDS) + len(USB_STAGE2_FIELDS) + 5 + 3 + 2 + len(USB_SERVICE_TAIL_FIELDS)
USB_INSTALL_STEPS = 'none checked a_install capacity writer writer_done verify_done'.split()
USB_SERVICE_EXITS = ('none not_present identity not_configured no_hello continue idle cap reboot link').split()
USB_STATUS = (
    'ok bad_request unknown state range crc sha storage not_found too_large image install link identity'
).split()


def usb_identity(words):
    """The build identity words (usb_service_identity.ipp): release version and image as hello shows them."""
    out = dict(zip(USB_IDENTITY_FIELDS, words))
    code = out.pop('release')
    out['version'] = '%d.%d.%d' % (code >> 16, code >> 8 & 0xFF, code & 0xFF)
    out['state'] = USB_IMAGE_STATES[out['state']] if out['state'] < len(USB_IMAGE_STATES) else out['state']
    out['image'] = '%08x' % out['image'] if out['state'] == 'known' else out['state']
    return out


def usb_service(regions, dump):
    """XY Forever USB service result block (version 8: 76 words), or None."""
    _peer_name, state_write_summary = _names()
    for r in regions:
        block = dump[r['offset'] : r['offset'] + r['bytes']]
        if r['bytes'] != 4 * USB_SERVICE_WORDS or struct.unpack_from('<I', block)[0] != USB_SERVICE_MAGIC:
            continue
        words = struct.unpack_from('<%dI' % USB_SERVICE_WORDS, block)
        at = len(USB_SERVICE_FIELDS)
        out = dict(zip(USB_SERVICE_FIELDS, words))
        record = dict(zip(USB_STAGE2_FIELDS, words[at : at + 8]))
        record['status'] = _peer_name(USB_STAGE2_STATUS, record['status'])
        out['stage2'] = record
        out['build'] = usb_identity(words[at + 8 : at + 13])
        reply = dict(zip(USB_REPLY_FIELDS, words[at + 13 : at + 16]))
        reply['out_since_ms'] &= ~1  # the current outage's start (0: replies get out)
        out['replies_lost'] = reply
        marker, greet = words[at + 16 : at + 18]  # which marker opened the menu: 0x800 "OS started", 0x401 a dev boot's
        out['boot_marker'] = dict(reason=hex(marker), greet=_peer_name(USB_GREET, greet))
        out.update(zip(USB_SERVICE_TAIL_FIELDS, words[at + 18 :]))
        out['install_step'] = _peer_name(USB_INSTALL_STEPS, out['install_step'])
        out['exit'] = _peer_name(USB_SERVICE_EXITS, out['exit'])
        for k in ('install_status', 'last_status'):
            out[k] = _peer_name(USB_STATUS, out[k])
        for k in ('magic', 'identity', 'a_identity', 'put_crc', 'heap_before', 'heap_after', 'a_last_refused'):
            out[k] = hex(out[k])
        for k in ('stock_callback', 'log_sink_before', 'power_status', 'boot_reason'):
            out[k] = hex(out[k])
        out['a_state_write'] = state_write_summary(out['a_state_write'])
        out['address'] = hex(r['address'])
        return out
    return None
