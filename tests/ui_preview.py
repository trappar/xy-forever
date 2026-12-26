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


KNOB1, KNOB2, KNOB3, M1, M3, M4, SHIFT = 10, 11, 12, 6, 8, 9, 55  # menu Key
PF_ON, PF_OURS, PF_UNAVAILABLE, PF_CHANGES, PF_MARKED = 1, 2, 4, 8, 16  # menu PackFlag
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


def web_menu(lib, fb, firmware):
    if firmware is None:
        lib.flow_start(1)
        lib.flow_home(b'Open-XY 0.0.8', 0, 0)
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


def mod_package(name, mod, kind, version='1.2.0', crc=MOD_CRC):
    manifest = json.dumps(
        {'schema': 'open-xy.module', 'schema_version': 1, 'id': mod, 'name': name, 'kind': kind, 'version': version}
        | {'imports': {'open-xy': '0.5'}}
    ).encode()
    head = struct.pack('<4sHHIIIII', b'XYMD', 4, 0, 32 + len(manifest), crc, 0, 32, len(manifest))
    return head.ljust(32, b'\0') + manifest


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


def mods_example(lib, settings=None, held=False):
    files = [(mod.encode(), mod_package(name, mod, kind)) for name, mod, kind in MODS]
    files[6] = (b'glass', files[6][1][:-4])  # cut short
    on = ['tide', 'paper', 'loose', 'bus', 'quiet']
    ran = {'tide': 0, 'paper': 0, 'bus': 0, 'quiet': 10, 'water': 0}
    lib.flow_mods(settings if settings is not None else mod_settings(on), files, mod_status(ran), b'', held=held)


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


def product_previews(lib, fb, out=None):
    """Every screen of the product build and its states, in the redesigned frame, as PNGs
    in out (None: none); returns {name: the texts its frame cut or drew past the screen} (the fit check's)."""
    cuts = {}
    lib.ui_cuts()

    def keep(name):
        cuts[name] = lib.ui_cuts()
        if out:
            png(out / name, pixels(fb))

    def save(name, status=b''):
        lib.flow_draw(fb, status)
        keep(name)

    def mods_save(name):
        lib.mods_draw(fb)
        keep(name)

    def start(changes=0):
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, changes)
        lib.flow_settings(b'')
        lib.flow_settings_rows(1, 0, 0)

    def row(index):  # home's row (knob 1 from the top), then knob 1's push
        lib.flow_turn(1, -9)
        lib.flow_turn(1, index)
        lib.flow_key(KNOB1)

    # Home: its rows, a change waiting (the changes row and its count), storage starting and unavailable, a note.
    start()
    save('home.png')
    start(2)
    lib.flow_home(b'OP-XY 1.2.1', 1 << 1, 2)
    save('home-changes.png')
    lib.flow_hold(SHIFT, 1)  # m4's label: apply
    save('home-changes-shift.png')
    lib.flow_hold(SHIFT, 0)
    start()
    lib.flow_storage(4)  # 193: checking (a full scan)
    save('home-storage-checking.png')
    lib.flow_wait_phase(1)  # its dot's other phase
    save('home-storage-checking-blink.png')
    lib.flow_wait_phase(0)
    lib.flow_storage(5)
    save('home-storage-repairing.png', b'After an unclean shutdown')
    lib.flow_storage(6)
    save('home-storage-unavailable.png')
    lib.flow_storage(1)
    save('home-note.png', b'First start done: OP-XY 1.2.1 is in the library and is the startup firmware.')
    save('home-recovery-again.png', b'Recovery files not saved. Next start tries again.')
    save('home-recovery-error.png', b'Recovery files not saved: storage error.')
    # Firmware: the bases, a check mark beside the startup one, "can't boot" on one that can't.
    start()
    lib.flow_startup(1)
    row(0)
    save('firmware.png')
    # What the next boot changes: another startup firmware picked, one waiting for its import.
    lib.flow_startup(2)
    save('firmware-picked.png')
    start()
    lib.flow_startup(1)
    lib.flow_pending(2)
    row(0)
    save('firmware-install.png')
    # A firmware marked for deletion ("delete"; m4 "undo"), and why the one that runs stays.
    start()
    lib.flow_startup(1)
    lib.flow_base_marks(1 << 2, 1 << 2)
    row(0)
    lib.flow_turn(1, 1)
    save('firmware-marked.png')
    lib.flow_turn(1, -1)
    lib.flow_base_note(b'OP-XY 1.2.1 stays: uninstall needs it.')
    save('firmware-stays.png')
    lib.flow_base_note(b'')
    lib.flow_base_marks(0, 0)
    # Content: reading, empty, its packs (a pack waiting for the next boot, a file not read yet, one not made for this
    # firmware), a pack's page, SHIFT's labels, a pack marked for deletion.
    start()
    row(1)
    save('content-reading.png')
    lib.flow_packs([], [], b'2,116 MiB free', b'')
    save('content-empty.png')
    packs = [
        (b'snaps', PF_ON | PF_OURS),
        (b'Douglas Carr', PF_OURS | PF_ON | PF_CHANGES),
        (b'opxy_content_x_1_0_0.tfw', PF_OURS),
        (b'Old pack', PF_OURS | PF_UNAVAILABLE),
    ]
    facts = [b'34.2 MiB', b'1.0.0', b'TE']
    lib.flow_packs(packs, facts, b'1,856 MiB free', b'')
    lib.flow_turn(1, 1)
    save('content.png')
    lib.flow_key(KNOB1)
    save('content-pack.png')
    lib.flow_key(M1)
    lib.flow_turn(1, 3)
    lib.flow_key(KNOB1)
    save('content-pack-unusable.png')
    lib.flow_key(M1)
    lib.flow_turn(1, -3)
    lib.flow_key(KNOB1)
    lib.flow_key(M1)
    lib.flow_hold(SHIFT, 1)
    save('content-shift.png')
    lib.flow_hold(SHIFT, 0)
    packs[3] = (packs[3][0], PF_OURS | PF_UNAVAILABLE | PF_MARKED | PF_CHANGES)
    lib.flow_packs(packs, facts, b'1,890 MiB free', b'')
    lib.flow_turn(1, 2)
    save('content-marked.png')
    # Mods (home's row only while an Open-XY starts next): reading, none, the list (one that did not load, one whose file is
    # bad, one switched on for the next boot), one kind, a kind without mods, "on only" with one turned off, a kind's page, SHIFT's
    # labels, a mod's page with why it did not load, turning on a bad file refused, damaged settings, a newer Open-XY's,
    # many mods with long names.
    start()
    lib.flow_home(b'Open-XY 0.0.9', 0, 0)
    row(2)
    save('mods-reading.png')
    lib.flow_mods(b'', [], b'', b'')
    save('mods-none.png')
    mods_example(lib)
    lib.flow_turn(2, 4)
    lib.flow_turn(3, 1)
    lib.flow_turn(2, -4)
    save('mods.png')
    lib.flow_turn(2, 5)
    lib.flow_key(KNOB2)
    save('mods-page.png')
    lib.flow_key(M1)
    lib.flow_turn(2, 9)
    save('mods-scrolled.png')
    lib.flow_turn(3, 1)
    save('mods-bad-file.png')
    lib.flow_turn(2, -9)
    lib.flow_turn(1, 5)
    save('mods-effects.png')
    lib.flow_hold(SHIFT, 1)
    save('mods-effects-shift.png')
    lib.flow_hold(SHIFT, 0)
    lib.flow_key(KNOB1)
    save('mods-kind-page.png')
    lib.flow_key(M1)
    lib.flow_turn(1, -4)
    save('mods-on-only.png')
    lib.flow_hold(SHIFT, 1)
    save('mods-on-only-shift.png')
    lib.flow_hold(SHIFT, 0)
    lib.flow_turn(2, 1)
    lib.flow_turn(3, -1)
    save('mods-on-only-one-off.png')
    lib.flow_mods(mod_settings([]), [(b'tide', mod_package('Tide', 'tide', 'synth'))], b'', b'')
    lib.flow_turn(1, 1)
    save('mods-none-on.png')
    lib.flow_turn(1, 2)
    save('mods-no-drums.png')
    kinds = ('synth', 'drum', 'sample', 'effect', 'player', 'extension')
    many = ['Retrospective Capture %03d' % i for i in range(121)]
    files = [(b'm%03d' % i, mod_package(name, 'm%03d' % i, kinds[i * 5 % 6])) for i, name in enumerate(many)]
    on = ['m%03d' % i for i in range(40)]
    ran = mod_status({mod: 0 if i % 3 else 28 for i, mod in enumerate(on)})
    lib.flow_mods(mod_settings(on), files, ran, b'')
    lib.flow_turn(2, -9)
    save('mods-121.png')
    lib.flow_turn(1, 5)
    lib.flow_turn(2, 9)
    save('mods-121-effects.png')
    lib.flow_turn(1, -9)
    lib.flow_turn(2, -40)
    mods_example(lib, settings=b'{')
    save('mods-damaged.png')
    mods_example(lib, settings=mod_settings(['tide', 'grit'], version=2))
    save('mods-newer.png')
    mods_example(lib, held=True)
    save('mods-kept-off.png')
    lib.flow_key(KNOB2)
    save('mods-kept-off-page.png')
    lib.flow_key(M1)
    lib.flow_key(M1)
    mods_example(lib)
    save('home-mods.png')
    mods_example(lib, held=True)
    save('home-mods-kept-off.png')
    mods_example(lib)
    # home with the Changes row a mod's change adds
    lib.flow_home(b'Open-XY 0.0.9', 1 << 2, 1)
    save('home-mods-change.png')
    lib.flow_hold(SHIFT, 1)
    save('home-mods-change-shift.png')
    lib.flow_hold(SHIFT, 0)
    lib.flow_changes([(b'Loose Ends', b'on', b' stays off.')])
    row(3)
    save('changes-mod.png')
    # Changes: each change and its new value; m4 undoes the selected one.
    start(2)
    lib.flow_changes([(b'Douglas Carr', b'on', b' stays off.'), (b'Old pack', b'delete', b' is kept.')])
    row(2)
    save('changes.png')
    # Settings: a section's settings and values, About's facts, a section's page, a setting's page (its values and what
    # the selected one does), the screen saver's.
    start()
    row(3)
    lib.flow_turn(1, 1)
    save('settings.png')
    lib.flow_turn(1, 2)
    save('settings-about.png')
    lib.flow_turn(1, -2)
    lib.flow_key(KNOB1)
    save('settings-section.png')
    lib.flow_key(KNOB1)
    save('settings-setting.png')
    lib.flow_key(M1)
    lib.flow_key(M1)
    lib.flow_turn(1, 1)
    lib.flow_key(KNOB1)
    lib.flow_key(KNOB1)
    save('settings-screen-saver.png')
    # Uninstall (About's last row): what it does, holding m4 (the band), its progress screen (each step's count;
    # a moment between counts holds the bar, no count), its failed end.
    start()
    row(3)
    lib.flow_turn(1, 3)
    lib.flow_turn(2, 3)
    lib.flow_key(KNOB2)
    for state, name in (
        (1, 'checking'),
        (3, 'previous'),
        (4, 'none'),
        (5, 'upgrade'),
        (6, 'incomplete'),
        (8, 'missing'),
    ):
        lib.flow_uninstall_check(state)
        save(f'uninstall-{name}.png')
    lib.flow_uninstall_check(7)
    save('uninstall-error.png')
    lib.flow_uninstall_says(b"The last content change isn't finished.", b'Boot first, then uninstall.')
    save('uninstall-error-switch.png')
    lib.flow_uninstall_check(3)  # back from a confirmed uninstall whose check found damaged files
    lib.flow_uninstall_note(b'Damaged files found, nothing changed.')
    save('uninstall-damaged.png')
    lib.flow_uninstall_note(b'')
    lib.flow_uninstall_check(2)
    save('uninstall.png')
    lib.flow_hold(M4, 1)
    for ms in range(0, 700, 100):
        lib.flow_hold_step(ms)
    save('uninstall-hold.png')
    lib.flow_hold(M4, 0)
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
            b"The system drive isn't as it should be.",
            b'Nothing changed: XY Forever is still installed.',
            b'',
        ),
        ('space', b'', b'Not enough space: free 62.4 MiB.', stays, b''),
        ('link', b'', b"Storage doesn't answer.", b'Turn the OP-XY off and on, then uninstall.', b''),
        ('files', b'', b"Can't restore OP-XY 1.2.1's files.", b'Boot first, then uninstall.', b''),
        ('install', b'', b"Can't install OP-XY 1.2.1.", stays, b''),
        ('again', b'', b"The OP-XY can't start as it is.", b'', b'Do not turn off: uninstall again.'),
        (
            'left',
            b'Open-XY 0.0.8 installed',
            b'Some XY Forever files are left.',
            b'Turn the OP-XY off and on to start it.',
            b'',
        ),
    ):
        lib.ui_render_end(fb, title or b'uninstall failed', end, next, again)
        keep(f'uninstall-end-{name}.png')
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
    lib.mods_progress(3600)  # the dot at the position blinks: its other phase 0.5 s on
    lib.mods_draw(fb)
    lib.mods_progress(4200)
    lib.mods_update(fb)
    keep('progress-4-step-2-of-3-blink.png')
    lib.mods_reset()
    lib.mods_saving(0, 0, 0)
    lib.mods_progress_title(b'Checking the OS')
    lib.mods_plan(1, 5)
    lib.mods_count(1 * MIB, 2_700_000, 1, 1)
    lib.mods_progress(1000)
    mods_save('progress-5-first-start.png')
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

    lib.mods_progress_title(b'Importing a content pack')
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
    # The first start's setup (an OS file's and the content's bytes in MiB; its content packs read: a moment
    # between counts).
    lib.mods_reset()
    lib.mods_saving(0, 0, 0)
    for step, title, (done, total, mb, phase), name in (
        (1, b'Checking the OS', (1 * MIB, 2_700_000, 1, 1), 'first-start-1.png'),
        (2, b'Adding firmware to the library', (2 * MIB, 2_700_000, 1, 5), 'first-start-2.png'),
        (3, b'Reading content', (52 * MIB, 125_791_215, 1, 1), 'first-start-3.png'),
        (4, b'Saving stock recovery files', (52 * MIB, 128_490_852, 1, 1), 'first-start-4.png'),
        (5, b'Reading content packs', (0, 0, 0, 0), 'first-start-5.png'),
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
    # The full-screen states: starting the OS, the question, a fault no menu follows, B's crash,
    # the screen saver.
    lib.ui_render_starting(fb, b'OP-XY 1.2.1', b'')
    keep('starting.png')
    lib.ui_render_checking(fb, 52)
    keep('checking-storage.png')
    lib.ui_render_waiting(fb, 52)
    keep('waiting-for-the-page.png')
    lib.ui_render_ask(fb)
    keep('ask.png')
    lib.ui_render_lines(fb, b"can't start", b'Internal link lost.', b'Turn the OP-XY off and on.', b'', b'')
    keep('fault.png')
    lib.ui_render_crash(fb, 0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003)
    keep('crash.png')
    lib.ui_render_saver(fb, 0, 0)
    keep('saver-1-start.png')
    lib.ui_render_saver(fb, 450, 0)
    keep('saver-2-later.png')
    lib.ui_render_saver(fb, 450, 0, True)
    keep('saver-3-powering.png')
    # Storage is there, the packs still being read; the packs can't be read, on home and the Content page.
    start()
    lib.flow_packs_wait(True)
    save('packs-1-reading.png')
    lib.flow_packs_wait(False)
    unread = ([], [b'', b'', b''], b'', b"Can't read content packs.")
    lib.flow_packs(*unread)
    save('packs-2-failed.png')
    row(1)
    lib.flow_packs(*unread)
    save('packs-3-failed-page.png')
    # The battery at the top right, USB and MTP left of it: charging, full, low, not known; on a page. The line while the
    # OP-XY powers the computer, on home and another page.
    start()
    lib.ui_battery(82, False, 640)
    save('battery-1-charging.png')
    lib.ui_chrome(b'v0.1.0', 3, b'')
    lib.ui_battery(100, False)
    save('battery-2-full-marks.png')
    lib.ui_battery(12, False, -300)
    save('battery-3-low-marks.png')
    lib.flow_hold(SHIFT, 1)
    save('battery-3a-all-shift.png')
    lib.flow_storage(4)
    save('battery-3b-storage-check.png')
    lib.flow_hold(SHIFT, 0)
    lib.flow_storage(6)
    save('battery-3c-unavailable.png')
    lib.flow_hold(SHIFT, 1)
    lib.ui_chrome(b'v0.1.0', 0, b'')
    save('battery-3d-unavailable-shift.png')
    lib.flow_storage(1)
    save('battery-3e-shift.png')
    lib.ui_chrome(b'v0.1.0', 1, b'')
    save('battery-3f-shift-usb.png')
    row(1)
    lib.flow_packs([(b'snaps', PF_ON | PF_OURS)], [b'', b'', b''], b'1,856 MiB free', b'')
    save('battery-3g-shift-page.png')
    lib.flow_hold(SHIFT, 0)
    start()
    lib.ui_chrome(b'v0.1.0', 3, b'')
    lib.flow_storage(1)
    row(1)
    save('battery-4-low-marks-page.png')
    start()
    lib.ui_chrome(b'v0.1.0', 1, b'')
    lib.ui_battery(-1, False)
    save('battery-5-not-known.png')
    lib.ui_battery(61, True, -970)
    save('battery-6-powering-home.png')
    row(1)
    save('battery-7-powering-content.png')
    # with mods kept off: home says both, the Mods page its own line first
    start()
    lib.flow_home(b'Open-XY 0.0.9', 0, 0)
    mods_example(lib, held=True)
    save('battery-8-powering-home-kept-off.png')
    row(2)
    mods_example(lib)
    save('battery-9-powering-mods.png')
    mods_example(lib, held=True)
    save('battery-10-powering-mods-kept-off.png')
    lib.ui_battery(-1, False)
    lib.ui_chrome(b'v0.1.0', 0, b'')
    return cuts


if __name__ == '__main__':
    main()
