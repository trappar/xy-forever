"""Build time (host/CMakeLists.txt): the production code the C++ tests run, cut from the sources as they are.

usage: extract.py ROOT OUT. Writes into OUT:
- role_a_dispatch.inc: role A's request dispatch in Stock121PeerSession::poll (peer_dispatch_test.cpp);
- lifecycle.inc: the write window's open/close/reopen and the server's open_window/close_engine
  (v3_write_lifecycle_test.cpp; only the Blackfin memory barrier is dropped);
- fake_fs.inc, default.inc: library_test.cpp's in-memory file system, and config.startup's prepare with the
  A/B cache updates it drives (v3_default_refresh_test.cpp);
- install_verify.inc: B's INSTALL read-back of the boot partition, verify and header_matches, and its look at the
  encrypted image before the commit
  (sim_stock_writer_test.cpp);
- content_row.inc, content_carry.inc: the Content page's row and its rows kept across a rescan
  (content_carry_test.cpp).
- persist.inc: the session-bound save request and fingerprint, and the package session (persist_usb_test.cpp).
- busy_rule.inc: the busy rule's states, storage_held and busy_refuses (busy_rule_test.cpp).
"""

import sys
from pathlib import Path

ROOT, OUT = Path(sys.argv[1]), Path(sys.argv[2])
sys.path.insert(0, str(ROOT / 'tests'))
from source_text import unit_text, usb_menu_text  # noqa: E402


def function(source, signature):
    start = source.index(signature)
    return source[start : source.index('\n}\n', start) + 3]


def line(source, signature):
    """A function written on one line."""
    start = source.index(signature)
    return source[start : source.index('\n', start) + 1]


def peer_dispatch():
    source = (ROOT / 'target/link/peer_services.cpp').read_text()
    start = source.index('    if (!role()) {', source.index('Result Stock121PeerSession::poll(U32 now)'))
    end = source.index('    } else {\n        if (active_) {', start)
    return source[start + len('    if (!role()) {\n') : end]


def lifecycle():
    storage = (ROOT / 'target/boot/cold_storage.cpp').read_text()
    server = ''.join(
        (ROOT / 'target/link' / n).read_text() for n in ('storage_server.cpp', 'storage_server_engine.ipp')
    )
    start = storage.index('const U32 dev_mounted')
    in_place = storage[start : storage.index('Result Stock121ReadOnlySession::begin_fresh(')]
    in_place = in_place[: in_place.rindex('}\n#include')]
    bodies = in_place + '\n'.join(
        function(storage, 'Result Stock121ReadOnlySession::' + name)
        for name in ('open_write_window(', 'close_write_window(', 'reopen_read_only(')
    )
    bodies = bodies.replace('XYF_SSYNC();', '')
    bodies = 'namespace cold_storage {\n' + bodies + '\n}\n'
    return bodies + '\n'.join(function(server, name) for name in ('bool open_window(', 'void close_engine('))


def default_refresh():
    usb = usb_menu_text(ROOT / 'target/menu')
    boot = unit_text(ROOT / 'target/boot/file_boot.cpp')
    ui = (ROOT / 'target/ui/key_ui_menu.ipp').read_text()
    fs = (ROOT / 'tests/native/library_test.cpp').read_text()
    fs = fs[fs.index('struct File {') : fs.index('static uint8_t scratch')]
    owner = function(usb, 'void a_set_default(').replace('cold_storage::Stock121ReadOnlySession&', 'TestFs&')
    for name, area in [('a_scan', 'scan_data'), ('a_plan', 'test_plan'), ('a_readback', 'readback')]:
        owner = owner.replace('state_write::' + name, 'reinterpret_cast<uintptr_t>(&' + area + ')')
    start = boot.index('if (xyf::state_write::collect(a_collector, command)) {')
    update = boot[boot.index('\n', start) : boot.index('        session.touch(now());', start)]
    bodies = 'namespace usb_menu {\n' + owner + '\n}\n'
    rescan = function(boot, 'U32 a_rescan(').replace('cold_storage::Stock121ReadOnlySession&', 'TestFs&')
    bodies += rescan.replace('    Result& r = result;\n', '')
    bodies += 'void a_commit() {\n' + update + '\n}\n'
    bodies += function(boot, 'U32 a_default_index(')
    bodies += 'namespace xyf_boot {\n' + function(boot, 'bool refresh_catalog()') + '\n}\n'
    bodies += 'namespace key_ui {\n' + function(ui, 'void refresh_catalog()') + '\n}\n'
    bodies += 'void settle_writes(bool = true) {}   // no write window in this harness\n'
    bodies += 'bool content_pending(const char*) { return false; } // content jobs have their own simulator tests\n'
    bodies += function(usb, 'const xyf::catalog::Item* catalog_item(')
    bodies += function(usb, 'void frame_id(char* out,')
    bodies += function(usb, 'U32 default_commit(U32 hash)')  # a prepared pick's A/B write
    bodies += function(usb, 'U32 prepare_now(const char* request_id')
    return fs, bodies


def persist():
    usb = usb_menu_text(ROOT / 'target/menu')
    mods = unit_text(ROOT / 'target/boot/mods_io.cpp')
    config = (ROOT / 'target/boot/mods_config.ipp').read_text()
    return '\n'.join(
        [
            function(usb, 'bool sha_equal(const uint8_t* a, const uint8_t* b) {'),
            'namespace xy_forever { namespace mods_io {',
            function(mods, 'void copy(char* out,'),
            function(mods, 'uint32_t index_of(const char* id) {'),
            function(mods, 'const char* version_text(uint32_t i, char'),
            function(mods, 'bool is_base(uint32_t i) {'),
            function(config, 'bool startup_applied('),
            function(mods, 'uint32_t job_begin(uint32_t stage) {'),
            function(mods, 'uint32_t mark() {'),
            # converging() and saving_startup() are single lines, followed by stays().
            function(mods, 'bool converging() {'),
            function(mods, 'void converge_done() {'),
            function(mods, 'uint32_t converge_request(uint32_t mode,'),
            function(mods, 'void converge_report(ConvergeView& v) {'),
            '}}',
            line(usb, 'bool startup_busy() {'),
            function(usb, 'bool external_change_blocked() {'),
            function(usb, 'bool serial_change(U32 type) {'),
            function(usb, 'void sweep_yield() {'),
            function(usb, 'uint32_t mtp_window() {'),
            function(usb, 'void frame_id(char* out,'),
            function(usb, 'void menu_converge(uint8_t seq,'),
            function(usb, 'void package_turn() {'),
            function(usb, 'void package_session(uint8_t seq,'),
        ]
    )


def busy_rule():
    usb = usb_menu_text(ROOT / 'target/menu')
    return function(usb, 'bool storage_held(U32 type) {') + function(usb, 'bool busy_refuses(U32 type, bool later) {')


def install_verify():
    usb = usb_menu_text(ROOT / 'target/menu')
    return (
        function(usb, 'bool header_matches(const uint8_t* sector, uint32_t size, uint32_t crc) {')
        + 'const U32 boot_none = 0, boot_unread = 3;\n'
        + line(usb, 'const U32 boot_tries')
        + function(usb, 'bool read_boot(U32 sector, U32 count) {')
        + function(usb, 'U32 boot_look(U32& seen) {')
        + function(usb, 'U32 boot_partition() {')
        + function(usb, 'U32 verify(U32 size, U32 crc) {')
        + ''.join(
            function(usb, signature)
            for signature in (
                'void open_words(',
                'bool install_key(',
                'bool image_opens(U32 size, U32 crc, bool written) {',
            )
        )
    )


def content_carry():
    source = ''.join(
        (ROOT / 'target/menu' / n).read_text() for n in ('usb_menu_pack_list.hpp', 'usb_menu_pack_list.cpp')
    )
    start = source.index('struct ContentRow {')
    row = source[start : source.index('};\n', start) + 3]
    copy, carry = (function(source, 'static void content_%s(' % name) for name in ('copy', 'carry'))
    return row, copy + line(source, 'static bool in_a_file(') + carry


OUT.mkdir(parents=True, exist_ok=True)
fake_fs, default = default_refresh()
row, carry = content_carry()
for name, text in (
    ('role_a_dispatch.inc', peer_dispatch()),
    ('lifecycle.inc', lifecycle()),
    ('fake_fs.inc', fake_fs),
    ('default.inc', default),
    ('install_verify.inc', install_verify()),
    ('content_row.inc', row),
    ('content_carry.inc', carry),
    ('persist.inc', persist()),
    ('busy_rule.inc', busy_rule()),
):
    (OUT / name).write_text(text)
