"""Render XY Forever screens on the host (same C++ as the device) to PNG.
Usage: uv run tests/ui_preview.py [OUTDIR] (mise run preview)  (default: private/xy-forever/previews). Offline only.
       uv run tests/ui_preview.py --web (mise run web-menu): the website's menu screens, WEB_MENUS."""

import json
import struct
import sys
from array import array
from pathlib import Path

import xyf_hosttest
from PIL import Image

WIDTH, HEIGHT, STRIDE = 480, 216, 256


def build():
    """The screens' C++ (the extension's ui module: host/bind/ui.cpp)."""
    return xyf_hosttest.module('ui')


def framebuffer(lib):
    return array('H', bytes(2 * lib.ui_framebuffer_halfwords()))


def rgb888(v):
    return bytes(((v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))


def pixels(fb):
    """Device layout -> rows of RGB888 (x left to right, y top to bottom)."""
    halves = fb[: WIDTH * STRIDE]
    colour = {v: rgb888(v) for v in set(halves)}  # a screen has few colours: each converted once
    last = (WIDTH - 1) * STRIDE  # x = 0 is the device's last column
    return [b''.join(map(colour.__getitem__, halves[last + y :: -STRIDE])) for y in range(HEIGHT)]


def shot(dp, fb):
    """fb as scripts/device/device_pass.py (dp) reads a screenshot: RGB rows in xyf_host's colours (host_screen screen_png,
    without its PNG round trip)."""
    del dp  # (its reader takes these rows)
    halves = fb[: WIDTH * STRIDE]
    colour = {
        v: bytes(((v >> 11) << 3 | v >> 13, (v >> 5 & 63) << 2 | (v >> 9 & 3), (v & 31) << 3 | (v >> 2 & 7)))
        for v in set(halves)
    }
    last = (WIDTH - 1) * STRIDE
    return [b''.join(map(colour.__getitem__, halves[last + y :: -STRIDE])) for y in range(HEIGHT)]


def png(path, rows, scale=2):
    image = Image.frombytes('RGB', (WIDTH, HEIGHT), b''.join(rows))
    image.resize((WIDTH * scale, HEIGHT * scale), Image.Resampling.NEAREST).save(path, 'PNG')


KNOB1, KNOB2, M1, M2, M3, M4, STOP, SHIFT = 10, 11, 6, 7, 8, 9, 52, 55  # menu Key
PF_ON, PF_UNAVAILABLE, PF_CHANGES, PF_MARKED = 1, 4, 8, 16  # menu PackFlag
STARTUP, DELETE, PACK, SETUP, BASE_DELETE, BASE_IMPORT, MOD, MOD_DELETE = range(1, 9)  # changes Kind
DELETED = b'Deleted at the next boot: m2 undoes it.'
MIB = 1 << 20


# The Home page's menu screens (web/src/pages/home.tsx), rendered, never drawn: test_ui_pages checks they are current.
WEB_ASSETS = Path(__file__).resolve().parents[1] / 'web/src/assets'
# Each Firmware screen with its selected row. The README keeps its original main menu.
WEB_MENUS = {
    'readme': (WEB_ASSETS / 'menu-open-xy.png', None),
    'opxy-121': (WEB_ASSETS / 'firmware-opxy-121.png', 0),
    'opxy-126': (WEB_ASSETS / 'firmware-opxy-126.png', 1),
    'open-xy': (WEB_ASSETS / 'firmware-open-xy.png', 2),
    'custom': (WEB_ASSETS / 'firmware-custom.png', 3),
}


# The tutorial's pictures: the step they belong to, whether a page follows it, and what is done in it.
TUTORIAL_PICTURES = {
    'skip': (0, True, ''),
    'address': (0, False, ''),
    '1': (1, True, ''),
    '1-device': (1, True, '1+ 1+'),
    '1-settings': (1, True, '1+ 1+ 1+'),
    '3': (3, True, ''),
    '4': (4, True, ''),
    '4-home': (4, True, 'm1'),
    '5': (5, True, ''),
    '5-tape-loop': (5, True, '2+'),
    '5-address': (5, False, ''),
    '6': (6, True, ''),
    '6-home': (6, True, 'm1'),
    '7': (7, True, ''),
    '7-one': (7, True, '1+ m2'),
    '7-none': (7, True, 'm3'),
    '7-stop': (7, True, 'stop'),
    '8': (8, True, ''),
}


def tutorial(lib, name):
    """The tutorial at the picture `name`."""
    step, linked, acts = TUTORIAL_PICTURES[name]
    lib.tutorial_at(step, True, linked)
    for act in acts.split():
        if act.endswith('+'):
            lib.tutorial_turn(int(act[0]), True)
        else:
            lib.tutorial_key({'m1': M1, 'm2': M2, 'm3': M3, 'stop': STOP}[act])


def web_menu(lib, fb, firmware):
    if firmware is None:
        lib.flow_example_library()
        lib.flow_default(2)
        lib.flow_startup(2)
        lib.flow_packs([(b'Pack %d' % i, PF_ON * (i < 3), 0) for i in range(4)], b'', b'')
        mods_example(lib)
    else:
        lib.flow_example_library()
        lib.flow_default(firmware)
        lib.flow_startup(firmware)
        lib.flow_base_marks(0, 0b1111)
        lib.flow_key(KNOB1)
        assert lib.flow_base_selected() == firmware
    lib.flow_draw(fb, b'')
    return pixels(fb)


# Open-XY's mods as made-up files (its docs/loadable-standard.md): name, ID, kind.
MODS = (
    ('Tide Organ', 'tide', 'synth'),
    ('Paper Drum', 'paper', 'drum'),
    ('Grit Box', 'grit', 'effect'),
    ('Loose Ends', 'loose', 'extension'),
    ('Quiet Room', 'quiet', 'effect'),
    ('Night Bus', 'bus', 'synth'),
    ('Glass Bell', 'glass', 'synth'),
    ('Slow Clock', 'clock', 'player'),
    ('Under Water', 'water', 'sample'),
)
MOD_CRC = 0x51AB0C12


def mod_manifest(name, mod, kind, version='1.2.0', about=None):
    fields = {'schema': 'open-xy.module', 'schema_version': 1, 'id': mod, 'name': name, 'kind': kind}
    fields |= {'version': version, 'imports': {'open-xy': '0.5'}}
    return json.dumps(fields | ({} if about is None else {'description': about})).encode()


def mod_package(name, mod, kind, version='1.2.0', crc=MOD_CRC, size=0, about=None):
    manifest = mod_manifest(name, mod, kind, version, about)
    size = max(size, 32 + len(manifest))
    head = struct.pack('<4sHHIIIII', b'XYMD', 4, 0, size, crc, 0, 32, len(manifest))
    return (head.ljust(32, b'\0') + manifest).ljust(size, b'\0')


def mod_settings(on, version=1, **more):
    modules = {mod: {'enabled': True} for mod in on}
    return json.dumps({'schema': 'open-xy.settings', 'schema_version': version, 'modules': modules} | more).encode()


def mod_status(reasons):
    """A status file of the last start: ID to reason (0 it loaded, 22 it was off)."""
    rows = {
        mod: {'state': {0: 'active', 22: 'off'}.get(why, 'refused'), 'reason': why, 'crc32': '%08x' % MOD_CRC}
        for mod, why in reasons.items()
    }
    return json.dumps(
        {'schema': 'open-xy.status', 'schema_version': 1, 'imports': {'open-xy': '0.6'}, 'modules': rows}
    ).encode()


HELD_CRASHES, HELD_MARKER, HELD_STARTS = 1, 2, 3  # open_xy::Held


def mods_example(lib, settings=None, held=0):
    files = [(mod.encode(), mod_package(name, mod, kind)) for name, mod, kind in MODS]
    files[6] = (b'glass', files[6][1][:-4])  # cut short
    on = ['tide', 'paper', 'loose', 'bus', 'quiet']
    ran = {'tide': 0, 'paper': 0, 'bus': 0, 'quiet': 10, 'water': 0}
    lib.flow_mods(settings if settings is not None else mod_settings(on), files, mod_status(ran), b'', held=held)


def about(lib, text):
    """The selected mod's description."""
    return lib.flow_mods_about(mod_manifest('', 'a', 'synth', about=text))


ABOUT = 'A tape stop and stutter for drum tracks. Turn the crush up slowly.'
LONG_ABOUT = (
    'A stereo tape delay that splits the input into grains. Freeze the buffer, scrub through it, and let two '
    'feedback paths drift apart as the flutter goes up.'
)
PACKS = [
    (b'snaps', PF_ON, 32 << 10),
    (b'Douglas Carr', PF_ON | PF_CHANGES, 34 << 10),
    (b'opxy_content_x_1_0_0.tfw', 0, 5 << 10),
    (b'Old pack', PF_UNAVAILABLE, 0),
]
CHANGES = [
    (STARTUP, 1, b'Open-XY 0.0.9'),
    (BASE_DELETE, 0, b'OP-XY 1.2.5'),
    (BASE_IMPORT, 1, b'OP-XY 1.2.6'),
    (DELETE, 0, b'Old pack'),
    (PACK, 1, b'Douglas Carr'),
    (PACK, 0, b'snaps'),
    (MOD_DELETE, 0, b'Grit Box'),
    (MOD, 1, b'Loose Ends'),
    (SETUP, 1, b''),
]


def main():
    if sys.argv[1:] == ['--web']:
        lib = build()
        fb = framebuffer(lib)
        for path, firmware in WEB_MENUS.values():
            png(path, web_menu(lib, fb, firmware))
            print(path)
        return
    if sys.argv[1:2] and sys.argv[1].startswith('-'):
        print(__doc__)
        return
    from xyf_dev.paths import PREVIEWS

    out = Path(sys.argv[1]) if sys.argv[1:] else PREVIEWS
    out.mkdir(parents=True, exist_ok=True)
    for folder in (out,):  # no stale screens left beside new ones
        for old in folder.glob('*.png'):
            old.unlink()
    lib = build()
    fb = framebuffer(lib)
    product_previews(lib, fb, out)
    print('\n'.join(str(p) for p in sorted(out.glob('**/*.png'))))


HOME_ROWS = ('firmware', 'packs', 'mods', 'device', 'settings')  # with an Open-XY that loads mods
CYCLE = b'Turn the OP-XY off and on, then open this page.'


def product_previews(lib, fb, out=None, small=None, touches=None):
    """Every screen of the product build and its states, as PNGs
    in out (None: none); returns {name: the texts its frame cut or drew past the screen} (the fit check's), in
    small {name: its lines too long for the body face} and in touches {name: the texts and marks that touch another}. Every message is the firmware's own (test_ui_screens)."""
    cuts, small, touches = {}, {} if small is None else small, {} if touches is None else touches
    lib.ui_cuts(), lib.ui_small(), lib.ui_touches()

    def keep(name):
        cuts[name], small[name], touches[name] = lib.ui_cuts(), lib.ui_small(), lib.ui_touches()
        if out:
            png(out / name, pixels(fb))

    def save(name, status=b''):
        lib.flow_draw(fb, status)
        keep(name)

    def mods_save(name):
        lib.mods_draw(fb)
        keep(name)

    def start(firmware=b'OP-XY 1.2.1', rows=PACKS):
        lib.flow_start(1)
        lib.flow_home(firmware, 0)
        lib.flow_settings(b'')
        lib.flow_settings_rows(1, 0, 0)
        lib.flow_refusal(b'')
        lib.flow_changes([], -1)
        lib.flow_packs(rows, b'1.8 GiB free', b'')

    def row(index):  # home's row (knob 1 from the top), then knob 1's push
        lib.flow_turn(1, -9)
        lib.flow_turn(1, index)
        lib.flow_key(KNOB1)

    def with_shift(name):  # SHIFT held
        lib.flow_hold(SHIFT, 1)
        save(name)
        lib.flow_hold(SHIFT, 0)

    def line(name, text, battery=None, alarm=False):  # what a computer does, or what must not be missed
        lib.ui_chrome(b'v0.1.0', 1, text, alarm)
        if battery:
            lib.ui_battery(*battery)
        save(name)
        lib.ui_battery(-1, False)
        lib.ui_chrome(b'v0.1.0', 0, b'')

    # Home: nothing waiting, changes (amber, "review" and its count), SHIFT held, storage on its way and gone, the lines
    # a start leaves, a change whose files are missing, no startup firmware, no room, no firmware.
    start()
    save('home.png')
    lib.flow_home(b'OP-XY 1.2.1', 1 << 1)
    lib.flow_changes([(PACK, 1, b'Douglas Carr'), (DELETE, 0, b'Old pack')], -1)
    save('home-changes.png')
    with_shift('home-changes-shift.png')
    start()
    for view, name in (3, 'checking'), (4, 'repairing'), (6, 'retry'), (5, 'unavailable'):
        lib.flow_storage(view)
        save(f'home-storage-{name}.png')
    save('home-link-lost.png', b'Internal link lost: turn the OP-XY off and on.')
    lib.flow_storage(1)
    for name, text in (
        ('usb-off', b"USB is off: this bootloader version isn't supported."),
        ('note', b'OP-XY 1.2.1 is in the library and starts next.'),
        ('note-previous', b'OP-XY 1.2.5 starts next, OP-XY 1.2.1 is on Firmware.'),
        ('recovery-again', b'Recovery files not saved: the next start tries again.'),
        ('recovery-error', b'Recovery files not saved: storage error.'),
        ('cannot-start', b"OP-XY 1.2.1 can't start: its file is damaged"),
        ('no-tfw', b'OP-XY 1.2.6 is incomplete: add its .tfw again.'),
        ('import-failed', b'Importing OP-XY 1.2.6 failed: not enough space.'),
        ('install-failed', b'Install failed: the old version is still installed.'),
        ('uninstall-failed', b'Uninstall failed: XY Forever is still installed.'),
    ):
        lib.flow_passing(text if name.startswith('note') else b'')  # (only for information)
        save(f'home-{name}.png', text)
    lib.flow_passing(b'')
    lib.flow_undo_offer(True)
    save('home-source-missing.png', b'Files are missing: m2 goes back to OP-XY 1.2.1.')
    lib.flow_undo_offer(False)
    install_again = b'Install failed: do not turn off, install again.'
    line('home-install-again.png', install_again, alarm=True)
    line('home-uninstall-again.png', b'Uninstall failed: do not turn off, uninstall again.', (61, True, -970), True)
    line('home-usb-stuck.png', b'USB is stuck: reconnect the cable.', alarm=True)
    lib.flow_storage(5)
    line('home-unavailable-install-again.png', install_again, alarm=True)
    lib.flow_storage(1)
    lib.flow_unchosen()
    save('home-unchosen.png')
    start()
    no_space = b'Not enough space: free 120 MiB more.'
    lib.flow_refusal(no_space)
    save('home-no-space.png')
    start()
    lib.flow_packs_wait(True)
    save('home-packs-reading.png')
    lib.flow_packs_wait(False)
    lib.flow_packs([], b'', b"Can't read the sound packs.")
    save('home-packs-failed.png')
    row(1)
    lib.flow_packs([], b'', b"Can't read the sound packs.")
    save('packs-failed.png')
    lib.flow_start(1)
    lib.flow_library_count(0)
    lib.flow_default(99)
    save('home-no-firmware.png')
    row(0)
    save('firmware-empty.png')
    # Firmware: the startup one, one that can be deleted, one that can't boot, the picks and marks, a full library.
    start()
    lib.flow_startup(1)
    row(0)
    save('firmware.png')
    lib.flow_base_marks(0, 1 << 2)
    lib.flow_turn(1, 1)
    save('firmware-delete.png')
    with_shift('firmware-shift.png')
    lib.flow_changes([(PACK, 1, b'Douglas Carr')], -1)
    save('firmware-changes.png')
    lib.flow_changes([], -1)
    lib.flow_refusal(b'Not enough space: free 120 MiB more.')
    save('firmware-no-space.png')
    lib.flow_refusal(b'')
    line('firmware-install-again.png', install_again, alarm=True)
    lib.flow_startup(2)
    save('firmware-picked.png')
    lib.flow_startup(1)
    lib.flow_base_marks(1 << 2, 1 << 2)
    save('firmware-marked.png')
    lib.flow_turn(1, -1)
    lib.flow_base_note(b'OP-XY 1.2.1 is kept for recovery.')
    save('firmware-stays.png')
    lib.flow_base_note(b'')
    lib.flow_base_marks(1 << 1, 1 << 1)  # the startup firmware marked: nothing to boot, on every page
    lib.flow_changes([(BASE_DELETE, 0, b'OP-XY 1.2.1')], -1)
    save('firmware-startup-marked.png')
    lib.flow_turn(1, 1)
    save('firmware-no-startup.png')
    lib.flow_turn(1, -1)
    lib.flow_key(M1)
    save('home-startup-marked.png')
    lib.flow_key(M1)
    save('review-startup-marked.png')
    lib.flow_key(M1)
    lib.flow_changes([], -1)
    lib.flow_key(KNOB1)
    lib.flow_turn(1, -9)
    lib.flow_base_marks(0, 1 << 3)
    lib.flow_turn(1, 2)
    save('firmware-cannot-boot.png')
    lib.flow_base_marks(0, 0)  # (OP-XY 1.2.1, kept for recovery)
    save('firmware-kept-cannot-boot.png')
    start()
    lib.flow_startup(1)
    lib.flow_pending(2)
    row(0)
    save('firmware-install.png')
    lib.flow_startup(2)
    save('firmware-install-picked.png')
    # The sound packs: being read, none, a few (one on for the next boot, a file not read yet, one whose record is
    # damaged), one to be deleted, no room, a failed save, as many as there can be.
    lib.flow_start(1)
    row(1)
    save('packs-reading.png')
    lib.flow_packs([], b'2.1 GiB free', b'')
    save('packs-empty.png')
    start()
    row(1)
    lib.flow_packs(PACKS, b'1.8 GiB free', b'')
    lib.flow_turn(1, 1)
    save('packs.png')
    with_shift('packs-shift.png')
    lib.flow_turn(1, 2)
    save('packs-unusable.png')
    marked = [*PACKS[:3], (PACKS[3][0], PF_UNAVAILABLE | PF_MARKED | PF_CHANGES, 0)]
    lib.flow_packs(marked, b'1.8 GiB free', b'')
    save('packs-marked.png')
    lib.flow_packs(marked, b'120 MiB short', b'')
    lib.flow_refusal(no_space)
    save('packs-no-space.png')
    lib.flow_refusal(b'')
    lib.flow_packs(PACKS, b'1.8 GiB free', b'')
    lib.flow_pack_result(b"Can't save the pack change.")
    save('packs-not-saved.png')
    lib.flow_pack_result(b'')
    lib.flow_packs([(b'Pack %d' % i, PF_ON * (i % 3 != 2), i << 10) for i in range(1, 257)], b'94.5 MiB free', b'')
    lib.flow_packs_more(True)
    save('packs-many.png')
    lib.flow_turn(1, 300)
    save('packs-many-end.png')
    lib.flow_packs_more(False)
    # Mods: being read, none, the list, each filter's kind of list, what is wrong with one or with all, many.
    open_xy = b'Open-XY 0.0.9'
    start(open_xy)
    row(2)
    save('mods-reading.png')
    lib.flow_mods(b'', [], b'', b'')
    save('mods-empty.png')
    mods_example(lib)
    lib.flow_turn(2, 3)
    lib.flow_key(M3)
    save('mods-no-description.png')
    about(lib, ABOUT)
    save('mods.png')
    lib.flow_key(KNOB1 + 2)
    save('mods-no-guide.png')
    lib.flow_key(KNOB1)  # dismiss the notice
    manifest = json.loads(mod_manifest('Paper Drum', 'paper', 'drum', about=ABOUT))
    manifest['how_to'] = 'Hold a key and turn knob 1 to change the pitch. Turn knob 2 to shorten the decay.'
    lib.flow_mods_about(json.dumps(manifest).encode())
    save('mods-guide-prompt.png')
    lib.flow_mods_note(b"Can't save the change.")
    save('mods-guide-boxed.png')
    lib.flow_mods_note(b'')
    lib.flow_key(KNOB1 + 2)
    save('mods-guide.png')
    lib.flow_key(M1)
    about(lib, ABOUT)
    with_shift('mods-shift.png')
    lib.flow_key(M2)
    save('mods-delete.png')
    lib.flow_key(M2)
    lib.flow_turn(2, 1)
    about(lib, LONG_ABOUT)
    save('mods-not-loaded.png')
    lib.flow_turn(2, 9)
    save('mods-bad-file.png')
    lib.flow_key(M3)
    save('mods-bad-file-refused.png')
    lib.flow_turn(1, 1)
    save('mods-on-only.png')
    lib.flow_turn(1, 1)
    save('mods-off-only.png')
    lib.flow_turn(1, 4)
    save('mods-effects.png')
    lib.flow_mods(mod_settings([]), [(b'tide', mod_package('Tide', 'tide', 'synth'))], b'', b'')
    lib.flow_turn(1, 4)
    save('mods-no-drums.png')
    lib.flow_turn(1, -9)
    many = ['Retrospective Capture %03d' % i for i in range(121)]
    kinds = ('synth', 'drum', 'sample', 'effect', 'player', 'extension')
    files = [(b'm%03d' % i, mod_package(name, 'm%03d' % i, kinds[i * 5 % 6])) for i, name in enumerate(many)]
    on = ['m%03d' % i for i in range(40)]
    lib.flow_mods(mod_settings(on), files, mod_status({mod: 0 if i % 3 else 28 for i, mod in enumerate(on)}), b'')
    lib.flow_turn(2, 60)
    save('mods-121.png')
    for name, more in (
        ('damaged', {'settings': b'{'}),
        ('newer', {'settings': mod_settings(['tide', 'grit'], version=2)}),
        ('paused', {'held': HELD_CRASHES}),
        ('paused-starts', {'held': HELD_STARTS}),
        ('paused-marker', {'held': HELD_MARKER}),
        ('not-resumed', {'held': HELD_CRASHES}),
        ('not-saved', {}),
    ):
        mods_example(lib, **more)
        lib.flow_turn(2, -99)
        notes = {'not-saved': b"Can't save the change.", 'not-resumed': b"Can't resume: try again."}
        lib.flow_mods_note(notes.get(name, b''))
        save(f'mods-{name}.png')
    lib.flow_mods_note(b'')
    lib.flow_mods(mod_settings([]), [(b'tide', mod_package('Tide', 'tide', 'synth'))], b'', b'', held=HELD_CRASHES)
    lib.flow_turn(1, 4)
    save('mods-paused-no-drums.png')
    with_shift('mods-paused-shift.png')
    lib.flow_turn(1, -9)
    long = mod_package('Retrospective Capture Extended', 'long', 'extension', '10.20.30-beta.4', size=12_900_000)
    lib.flow_mods(b'', [(b'long', long)], b'', b'')
    about(lib, LONG_ABOUT)
    save('mods-long.png')
    lib.flow_mods_note(b"Can't save the change.")
    save('mods-long-boxed.png')
    lib.flow_mods_note(b'')
    lib.flow_key(M1)
    for name, held in ('home-mods', 0), ('home-mods-paused', HELD_CRASHES):
        mods_example(lib, held=held)
        save(f'{name}.png')
    # Review: every kind of row, one, more than fit, a refusal.
    start()
    lib.flow_changes(CHANGES, 2)
    lib.flow_key(M1)
    save('review.png')
    with_shift('review-shift.png')
    lib.flow_changes_note(b"It's marked for deletion: undo that first.")
    save('review-refused.png')
    lib.flow_changes_note(b'')
    lib.flow_turn(1, 9)
    save('review-end.png')
    lib.flow_changes([(MOD, 1, b'Loose Ends')], -1)
    lib.flow_turn(1, -9)
    save('review-one.png')
    lib.flow_changes([], -1)
    save('review-empty.png')
    with_shift('review-empty-shift.png')
    lib.flow_changes_note(b"Can't save the pack change.")
    save('review-empty-refused.png')
    lib.flow_changes_note(b'')
    # Settings: each row, its lines.
    start()
    row(9)
    for i in range(5):
        save(f'settings-{i + 1}.png')
        lib.flow_turn(1, 1)
    lib.flow_turn(1, -9)
    with_shift('settings-shift.png')
    for name, note in (
        ('newer', b'The settings are from a newer XY Forever.'),
        ('loading', b'Settings are still being read.'),
        ('not-saved', b'Settings not saved: change the value again.'),
        ('no-storage', b"Settings not saved: storage doesn't answer."),
    ):
        lib.flow_settings(note)
        save(f'settings-{name}.png')
    lib.flow_settings(b'')
    # Device: each row, without the chip's version; with it, and after an install that did not finish, also over a box.
    start()
    row(2)
    for i in range(4):
        save(f'device-{i + 1}.png')
        lib.flow_turn(1, 1)
    lib.flow_turn(1, -9)
    with_shift('device-shift.png')
    for name, now, unfinished in ('version', 1, 0), ('unfinished', 0, 2):
        lib.flow_bluetooth(now, unfinished, 6)
        save(f'device-{name}.png')
        line(f'device-{name}-boxed.png', b'USB: checking files')
    lib.flow_turn(1, 1)
    save('device-unfinished-tutorial.png')
    lib.flow_bluetooth(1, 0, 6)
    save('device-tutorial.png')
    lib.flow_bluetooth(0, 0, 0)
    lib.flow_turn(1, 1)
    lib.flow_key(M3)
    save('about.png')
    lib.flow_key(M1)
    for name in TUTORIAL_PICTURES:
        tutorial(lib, name)
        lib.tutorial_draw(fb)
        keep(f'tutorial-{name}.png')
    # Uninstall: what it restores, why it can't, a short tap, the hold; its progress and its ends.
    lib.flow_turn(1, 1)
    lib.flow_key(M3)
    for state, name in (
        (1, 'checking'),
        (3, 'previous'),
        (4, 'none'),
        (5, 'upgrade'),
        (6, 'incomplete'),
        (7, 'error'),
        (8, 'missing'),
    ):
        lib.flow_uninstall_check(state)
        save(f'uninstall-{name}.png')
    lib.flow_uninstall_check(7)
    lib.flow_uninstall_says(b"The last content change isn't finished.", b'Boot first, then uninstall.')
    save('uninstall-error-switch.png')
    lib.flow_uninstall_says(b'Bluetooth does not answer.', CYCLE)
    save('uninstall-error-bluetooth.png')
    lib.flow_uninstall_check(3)
    lib.flow_uninstall_note(b'Damaged files found, nothing changed.')
    save('uninstall-damaged.png')
    lib.flow_uninstall_note(b'')
    lib.flow_uninstall_check(2)
    save('uninstall.png')
    with_shift('uninstall-shift.png')
    lib.flow_key(M2)
    save('uninstall-tap.png')
    lib.flow_hold(M2, 1)
    for ms in range(0, 700, 100):
        lib.flow_hold_step(ms)
    save('uninstall-hold.png')
    lib.flow_hold(M2, 0)
    lib.flow_library([(b'previous', b'Open-XY', b'0.0.9 full memory test build', 2, 1, 2048)], 0)
    row(2)
    lib.flow_turn(1, 9)
    lib.flow_key(M3)
    lib.flow_uninstall_check(3)
    save('uninstall-long.png')
    lib.mods_reset()
    for name, line, stage, done, total, unit in (
        ('uninstall-1-files.png', b'Checking stock recovery', 2, 40 * MIB, 128_164_188, 2),
        ('uninstall-1-check.png', b'Checking OP-XY 1.2.1', 3, 1 * MIB, 2_373_336, 2),
        ('uninstall-2-content.png', b'Restoring OP-XY 1.2.1 content', 4, 52 * MIB, 125_790_852, 2),
        ('uninstall-2-check-content.png', b'Checking OP-XY 1.2.1 content', 5, 40 * MIB, 125_790_852, 2),
        ('uninstall-3-restore.png', b'Restoring OP-XY 1.2.1', 7, 2 * MIB, 2_373_336, 2),
        ('uninstall-3-publish.png', b'Publishing OP-XY 1.2.1', 8, 1, 1, 0),
        ('uninstall-4-write.png', b'Installing OP-XY 1.2.1', 10, 1 * MIB, 2_373_336, 2),
        ('uninstall-4-verify.png', b'Verifying OP-XY 1.2.1', 10, 1 * MIB, 2_373_336, 2),
        ('uninstall-5-list.png', b'Removing XY Forever files', 11, 0, 0, 1),
        ('uninstall-5-remove.png', b'Removing XY Forever files', 11, 84, 212, 1),
        ('uninstall-5-restart.png', b'Restarting into OP-XY 1.2.1', 11, 1, 1, 0),
    ):
        lib.mods_uninstall(line, stage, done, total, unit, 0)
        mods_save(name)
    stays, web = b'XY Forever is still installed: uninstall again.', b"Add OP-XY 1.2.1's .tfw on the website."
    for name, title, end, next, again in (  # its ends (usb_menu_uninstall.cpp uninstall_says)
        ('missing', b'', b"OP-XY 1.2.1's factory files are missing.", web, b''),
        ('none', b'', b'There is no OS to restore.', web, b''),
        ('changed', b'', b'The files to restore have changed.', stays, b''),
        ('read', b'', b"Can't read the files to restore.", stays, b''),
        (
            'drive',
            b'',
            b'Some system files are missing or wrong.',
            b'Reinstall OP-XY 1.2.1: hold COM at power-on.',
            b'',
        ),
        ('space', b'', b'Not enough space: free 62.4 MiB.', stays, b''),
        ('link', b'', b"Storage doesn't answer.", b'Turn the OP-XY off and on, then uninstall.', b''),
        ('files', b'', b"Can't restore OP-XY 1.2.1's files.", b'Boot first, then uninstall.', b''),
        ('content', b'', b"The last content change isn't finished.", b'Boot first, then uninstall.', b''),
        ('workspace', b'', b"Can't restore the workspace.", stays, b''),
        ('install', b'', b"Can't install OP-XY 1.2.1.", stays, b''),
        ('again', b'', b"The OP-XY can't start as it is.", b'', b'Do not turn off, uninstall again.'),
        (
            'left',
            b'Open-XY 0.0.8 installed',
            b'Some XY Forever files are left.',
            b'Turn the OP-XY off and on to start it.',
            b'',
        ),
        (
            'may-be-left',
            b'OP-XY 1.2.1 installed',
            b'Some XY Forever files may be left.',
            b'Turn the OP-XY off and on to start it.',
            b'',
        ),
    ):
        lib.ui_render_end(fb, title or b'uninstall failed', end, next or again)
        keep(f'uninstall-end-{name}.png')
    # The Bluetooth pages: the versions, the install from the hold to its end, Uninstall's step before it.
    chip = lambda now, unfinished, have: lib.flow_bluetooth(now, unfinished, sum(1 << v for v in have))
    on = lambda phase, power=2, cable=False, percent=0, title=b'', line=b'': lib.flow_bluetooth_page(
        phase, power, cable, percent, title, line
    )
    start()
    chip(1, 0, ())
    row(2)
    lib.flow_key(KNOB1)
    save('bluetooth-01-versions-no-file.png')
    chip(0, 0, ())
    save('bluetooth-02-versions-no-answer.png')
    start()
    chip(1, 0, (2,))
    row(2)
    lib.flow_key(KNOB1)
    save('bluetooth-03-versions.png')
    lib.flow_key(M3)
    on(1)
    save('bluetooth-04-before.png')
    lib.flow_hold(M2, 1)
    lib.flow_held(700)
    save('bluetooth-05-hold.png')
    lib.flow_hold(M2, 0)
    save('bluetooth-06-let-go.png')
    lib.flow_hold(M2, 1)
    lib.flow_hold(M2, 0)
    lib.flow_key(M1)
    lib.flow_key(M3)
    for name, page in (
        ('bluetooth-07-power.png', (1, 1)),
        ('bluetooth-08-installs.png', (2, 2, False, 56)),
        ('bluetooth-09-done.png', (3, 0, False, 0, b'Bluetooth 1.0.2 is installed')),
        ('bluetooth-10-stopped.png', (4, 0, False, 0, b'Bluetooth does not answer', CYCLE)),
    ):
        on(*page)
        save(name)
    start()
    chip(1, 0, (2,))
    lib.flow_bluetooth_asks(b'OP-XY 1.2.6', 0)
    for name, power in ('bluetooth-14-question.png', 2), ('bluetooth-15-question-power.png', 1):
        on(1, power)
        save(name)
    lib.flow_key(M1)
    save('bluetooth-16-not-now.png')
    start()
    chip(1, 2, (1, 2))
    row(2)
    lib.flow_key(KNOB1)
    on(1)
    save('bluetooth-11-unfinished.png')
    for name, have in ('bluetooth-12-uninstall.png', (1,)), ('bluetooth-13-uninstall-no-file.png', ()):
        start()
        chip(2, 0, have)
        row(2)
        lib.flow_turn(1, 30)
        lib.flow_key(KNOB1)
        save(name)
    chip(1, 0, ())
    # A plan's progress screen (the "E - Dots" design): one step (no "step n of N") early, in the middle,
    # nearly done; a plan's step; the first start's; saving settings (one write: no count), alone and as a plan's last
    # step; an import before it knows its files ("0 of ..."), then counting, then STOP pressed (the orange line).
    for name, title, plan, done, total in (
        ('progress-1-early.png', b'Installing content', 0, 48, 400),
        ('progress-2-middle.png', b'Installing content', 0, 200, 400),
        ('progress-3-nearly-done.png', b'Installing content', 0, 372, 400),
        ('progress-4-step-2-of-3.png', b'Installing content', 2, 120, 400),
    ):
        lib.mods_reset()
        lib.mods_saving(1, done, total)
        lib.mods_progress_title(title)
        lib.mods_plan(plan, 3 if plan else 0)
        lib.mods_progress(3000)
        mods_save(name)
    lib.mods_progress(3600)  # the dot at the position pulses: at its darkest
    lib.mods_draw(fb)
    lib.mods_progress(3600 + 256 + 512)
    lib.mods_frame(fb)
    keep('progress-4-step-2-of-3-blink.png')
    lib.mods_reset()
    lib.mods_saving(0, 0, 0)
    lib.mods_progress_title(b'Checking the OS')
    lib.mods_plan(1, 5)
    lib.mods_count(1 * MIB, 2_700_000, 1, 1)
    lib.mods_progress(1000)
    mods_save('progress-5-count.png')
    for name, title, plan in (
        ('progress-6-saving.png', b'Saving settings', 0),
        ('progress-7-saving-step-3-of-3.png', b'Saving settings', 3),
        ('progress-7-switching-mods.png', b'Switching mods', 1),
    ):
        lib.mods_reset()
        lib.mods_saving(2, 0, 1)
        lib.mods_progress_title(title)
        lib.mods_plan(plan, 3 if plan else 0)
        lib.mods_progress(3000)
        mods_save(name)
    lib.mods_reset()
    lib.mods_saving(0, 0, 0)
    # A plan's steps share the dots by their expected time (step_times.hpp): dc (226.6 MB) imported, then
    # turned on with snaps, then the settings saved; dc's import fills most of the grid
    dc = [*lib.pack_steps_ms([[0, 1, 226_559_648, 0], [3, 0, 0, 1733]]), lib.step_ms(b'record')]

    def weights(step, times):
        lib.mods_plan_weights(sum(times[: step - 1]), times[step - 1], sum(times))

    lib.mods_progress_title(b'Importing a sound pack')
    lib.mods_plan_step(1, 3, 0, 0)
    weights(1, dc)
    lib.mods_progress(3000)
    mods_save('progress-8-import-unknown.png')
    lib.mods_progress_title(b'Importing Douglas Carr')
    lib.mods_plan_step(1, 3, 88, 240)
    lib.mods_progress(4000)
    mods_save('progress-9-import.png')
    lib.mods_plan_step(1, 3, 240, 240)
    lib.mods_progress(4500)
    mods_save('progress-9-import-done.png')
    for name, title, step, done, total, times in (
        ('progress-11-pack-on.png', b'Turning on Douglas Carr', 2, 0, 318, dc),
        (
            'progress-12-pack-delete.png',
            b'Deleting snaps',
            1,
            14,
            25,
            [*lib.pack_steps_ms([[1, 0, 0, 25], [2, 0, 0, 0]]), lib.step_ms(b'record')],
        ),
    ):
        lib.mods_progress_title(title)
        lib.mods_plan_step(step, 3, done, total)
        weights(step, times)
        lib.mods_progress(5000)
        mods_save(name)
    lib.mods_progress_title(b'Importing Douglas Carr')
    lib.mods_plan_step(1, 3, 88, 240)
    weights(1, dc)
    lib.mods_progress(6000)
    lib.mods_key(M1, 1)
    mods_save('progress-10-stopping.png')
    # STOP while it installs content or saves: it goes on to the plan's end, then the menu
    lib.mods_reset()
    lib.mods_saving(1, 120, 400)
    lib.mods_progress_title(b'Installing content')
    lib.mods_plan(2, 3)
    lib.mods_progress(3000)
    lib.mods_key(M1, 1)
    mods_save('progress-10-stopping-later.png')
    # The first start's setup (an OS file's and the content's bytes in MiB; its content packs read: a moment
    # between counts).
    lib.mods_reset()
    lib.mods_setup(True)
    lib.mods_saving(0, 0, 0)
    for step, title, (done, total, mb, phase), name in (
        (1, b'Checking the OS', (1 * MIB, 2_700_000, 1, 1), 'first-start-1.png'),
        (2, b'Adding firmware to the library', (2 * MIB, 2_700_000, 1, 5), 'first-start-2.png'),
        (3, b'Reading content', (52 * MIB, 125_791_215, 1, 1), 'first-start-3.png'),
        (4, b'Saving stock recovery files', (52 * MIB, 128_490_852, 1, 1), 'first-start-4.png'),
        (5, b'Reading sound packs', (0, 0, 0, 0), 'first-start-5.png'),
    ):
        lib.mods_progress_title(title)
        lib.mods_plan(step, 6)
        lib.mods_setup_weights(step)  # each step's share its expected time's
        lib.mods_count(done, total, mb, phase)
        lib.mods_counted(0)
        lib.mods_progress(1000 * step)
        mods_save(name)
    lib.mods_saving(2, 0, 1)
    lib.mods_progress_title(b'Saving settings')
    lib.mods_plan(6, 6)
    lib.mods_setup_weights(6)
    lib.mods_progress(6000)
    mods_save('first-start-6.png')
    lib.mods_reset()
    # The full-screen states: starting the OS, a wait, the question, a fault no menu follows, B's crash, the screen saver.
    lib.ui_render_starting(fb, b'')
    keep('starting-logo.png')
    lib.ui_render_starting(fb, b'OP-XY 1.2.1')
    keep('starting.png')
    lib.ui_render_starting(fb, b'OP-XY 1.2.6', b'Open-XY 0.0.9')
    keep('starting-once.png')
    lib.ui_render_checking(fb, 52 * 256)
    keep('checking-storage.png')
    lib.ui_render_waiting(fb, 1800)
    keep('waiting-for-the-page.png')
    lib.ui_render_ask(fb, 1000)
    keep('ask.png')
    cycle, com = b'Turn the OP-XY off and on.', b'To recover, hold COM at power-on.'
    for name, why, todo in (
        ('keys', b"The keys don't answer.", cycle),
        ('link', b"Storage doesn't answer.", cycle),
        ('copy', b"Can't load the firmware.", cycle),
        ('none', b'No firmware can start.', cycle),
        ('recover', b'No firmware can start.', com),  # and no whole XY Forever or OS is installed
    ):
        lib.ui_render_fault(fb, why, todo)
        keep(f'fault-{name}.png')
    for name, cause, at, caller, where in (
        ('', 0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003),
        ('-longest', 0x22, 0xFFFFFFFF, 0xDDDDDDDD, 0x000C0000),
        ('-unknown', 0x3F, 0x8AB03D14, 0x8AB05A20, 0),
    ):
        lib.ui_render_crash(fb, cause, at, caller, where)
        keep(f'crash{name}.png')
    for name, frames, warns in ('1-start', 0, False), ('2-later', 900, False), ('3-powering', 900, True):
        lib.ui_render_saver(fb, frames, 0, warns)
        keep(f'saver-{name}.png')
    # The marks: the battery (charging, full, low), USB and MTP, SHIFT; the OP-XY charging the computer.
    start()
    lib.ui_battery(82, False, 640)
    save('marks-charging.png')
    lib.ui_chrome(b'v0.1.0', 3, b'')
    lib.ui_battery(100, False)
    save('marks-full.png')
    lib.ui_chrome(b'v0.1.0', 3 | 4 | 8, b'')
    lib.ui_battery(12, False, -300)
    save('marks-low.png')
    lib.ui_chrome(b'v0.1.0', 0, b'')
    lib.ui_battery(61, True, -970)
    save('home-powering.png')
    row(1)
    lib.flow_packs(PACKS, b'1.8 GiB free', b'')
    save('packs-powering.png')
    # Everything at once: every mark with SHIFT held, a line in the status box, the longest names, on every page.
    long_name = 'Polyphonic Tape Grain Delay Extended'
    lib.ui_chrome(b'v0.1.0', 3, b'USB: checking files')
    lib.ui_battery(82, False, 640)
    for shift in (False, True):
        library = [(b'f%d' % i, b'Open-XY', b'0.0.%d full memory test build' % i, 2, 1, 65535) for i in range(12)]
        lib.flow_library(library, 3)
        lib.flow_startup(3)
        lib.flow_storage(1)
        lib.flow_changes([(kind, i & 1, long_name[:31].encode()) for i, kind in enumerate((1, 2, 3, 5, 6, 7) * 7)], 2)
        lib.flow_mods(
            mod_settings(['m0']),
            [
                (b'm%d' % i, mod_package(long_name[:31], 'm%d' % i, 'extension', '10.20.30-beta.4', size=9 << 20))
                for i in range(12)
            ],
            b'',
            b'',
        )
        packs = [(b'opxy_content_field_recordings_%d_1_1_0.tfw' % i, i & 1, 1500 << 10) for i in range(12)]
        for page in ('home', 'firmware', 'packs', 'mods', 'device', 'settings', 'review', 'uninstall'):
            if page in HOME_ROWS:
                row(HOME_ROWS.index(page))
            elif page == 'review':
                lib.flow_key(M1)
            elif page == 'uninstall':
                row(HOME_ROWS.index('device'))
                lib.flow_turn(1, 9)
                lib.flow_key(M3)
                lib.flow_uninstall_check(6)
            lib.flow_packs(packs, b'999.9 MiB short', b'')
            if shift:
                with_shift(f'all-{page}-shift.png')
            else:
                save(f'all-{page}.png')
            while lib.flow_screen():
                lib.flow_key(M1)
    lib.ui_battery(-1, False)
    lib.ui_chrome(b'v0.1.0', 0, b'')
    return cuts


if __name__ == '__main__':
    main()
