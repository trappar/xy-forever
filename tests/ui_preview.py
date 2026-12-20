"""Render XY Forever screens on the host (same C++ as the device) to PNG.
Usage: uv run tests/ui_preview.py [OUTDIR] (mise run preview)  (default: private/xy-forever/previews). Offline only.
       uv run tests/ui_preview.py --web (mise run web-menu): the website's menu screens, WEB_MENUS."""

import sys
import tempfile
from array import array
from pathlib import Path

import xyf_hosttest
from PIL import Image

WIDTH, HEIGHT, STRIDE = 480, 216, 256


def build():
    """The screens' C++ (the extension's ui module: hosttest/bind/ui.cpp)."""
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
    """fb as scripts/device_pass.py (dp) reads a screenshot: RGB rows in xyf_host's colours (host_screen screen_png,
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


KNOB1, KNOB2, M1, M3, M4, SHIFT = 10, 11, 6, 8, 9, 55  # xyf_menu Key
PF_ON, PF_OURS, PF_UNAVAILABLE, PF_CHANGES, PF_MARKED = 1, 2, 4, 8, 16  # xyf_menu PackFlag
MIB = 1 << 20


# The Home page's menu screens (web/src/pages/home.tsx), rendered, never drawn: test_ui_pages checks they are current.
WEB_ASSETS = Path(__file__).resolve().parents[1] / 'web/src/assets'
# The Home page's boot diagram, one menu screen per firmware it boots: its file, and the library entry's name
WEB_MENUS = {
    'official': (WEB_ASSETS / 'menu-official.png', b'OP-XY 1.2.1'),
    'open-xy': (WEB_ASSETS / 'menu-open-xy.png', b'Open-XY 0.0.8'),
    'custom': (WEB_ASSETS / 'menu-custom.png', b'My build'),
}


def web_menu(lib, fb, firmware=b'OP-XY 1.2.1'):
    """The menu's home screen with firmware the selected entry, no changes waiting."""
    lib.flow_start(1)
    lib.flow_mods_off()
    lib.flow_home(firmware, 0, 0, 0)
    lib.flow_draw(fb, b'')
    return pixels(fb)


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
    from xy_forever.paths import PREVIEWS

    out = Path(sys.argv[1]) if sys.argv[1:] else PREVIEWS
    out.mkdir(parents=True, exist_ok=True)
    for folder in (out, out / 'mods', out / 'offline', out / 'stage2'):  # #418: no stale screens left beside new ones
        for old in folder.glob('*.png'):
            old.unlink()
    with tempfile.TemporaryDirectory() as tmp:
        lib = build()
        fb = framebuffer(lib)
        product_previews(lib, fb, out)
        mods_previews(lib, fb, out / 'mods')
        offline_previews(lib, fb, out / 'offline')
        stage2_previews(tmp, out / 'stage2')
    print('\n'.join(str(p) for p in sorted(out.glob('**/*.png'))))


def product_previews(lib, fb, out=None):
    """#418: every screen of the product build (mods off, #393) and its states, in the redesigned frame (#187), as PNGs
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
        lib.flow_mods_off()
        lib.flow_home(b'OP-XY 1.2.1', 0, 0, changes)
        lib.flow_settings(2, 0, b'')
        lib.flow_settings_rows(1, 0, 0)

    def row(index):  # home's row (knob 1 from the top), then knob 1's push
        lib.flow_turn(1, -9)
        lib.flow_turn(1, index)
        lib.flow_key(KNOB1)

    # Home: its rows, a change waiting (the changes row and its count), storage starting and unavailable, a note, no
    # firmware.
    start()
    save('home.png')
    start(2)
    lib.flow_home(b'OP-XY 1.2.1', 0, 1 << 1, 2)
    save('home-changes.png')
    start()
    lib.flow_storage(4)  # 193: checking (a full scan)
    save('home-storage-checking.png')
    lib.flow_wait_phase(1)  # #418: its dot's other phase
    save('home-storage-checking-blink.png')
    lib.flow_wait_phase(0)
    lib.flow_storage(5)
    save('home-storage-repairing.png', b'After an unclean shutdown')
    lib.flow_storage(6)
    save('home-storage-unavailable.png')
    lib.flow_storage(1)
    save('home-note.png', b'First start done: OP-XY 1.2.1 is in the library and is the default.')
    lib.flow_start(2)
    lib.flow_mods_off()
    save('home-no-firmware.png')
    # Firmware (base . running / boots next) and a base's own page.
    start()
    lib.flow_bases(2, 1, 0)
    lib.flow_differ(1)  # #407: the first start found OS 1.2.1's content changed
    row(0)
    save('firmware.png')
    lib.flow_turn(1, -1)
    lib.flow_key(KNOB1)
    save('firmware-base.png')
    # A firmware marked for deletion (its dot, "delete"; m4 "undo"), and why the one that runs stays.
    start()
    lib.flow_bases(1, 1, 0)
    lib.flow_base_marks(1 << 2, 1 << 2)
    row(0)
    lib.flow_turn(1, 1)
    save('firmware-marked.png')
    lib.flow_turn(1, -1)
    lib.flow_base_note(b'OP-XY 1.2.1 stays: uninstall and mods need it.')
    save('firmware-stays.png')
    lib.flow_base_note(b'')
    lib.flow_base_marks(0, 0)
    # Content: reading, empty, its packs (a pack waiting for the next boot, a file not read yet, one not made for this
    # firmware), a pack's page, SHIFT's labels, a pack marked for deletion.
    start()
    row(1)
    save('content-reading.png')
    lib.flow_packs([], [], b'2116.3 MiB free', b'')
    save('content-empty.png')
    packs = [
        (b'snaps', PF_ON | PF_OURS),
        (b'Douglas Carr', PF_OURS | PF_ON | PF_CHANGES),
        (b'opxy_content_x_1_0_0.tfw', PF_OURS),
        (b'Old pack', PF_OURS | PF_UNAVAILABLE),
    ]
    facts = [b'34.2 MiB', b'official firmware', b'1.0.0', b'TE']
    lib.flow_packs(packs, facts, b'1856.0 MiB free', b'')
    lib.flow_turn(1, 1)
    save('content.png')
    lib.flow_key(KNOB1)
    save('content-pack.png')
    lib.flow_key(M1)
    lib.flow_hold(SHIFT, 1)
    save('content-shift.png')
    lib.flow_hold(SHIFT, 0)
    packs[3] = (packs[3][0], PF_OURS | PF_UNAVAILABLE | PF_MARKED | PF_CHANGES)
    lib.flow_packs(packs, facts, b'1890.2 MiB free', b'')
    lib.flow_turn(1, 2)
    save('content-marked.png')
    # Changes: each change and its new value; m4 undoes the selected one.
    start(2)
    lib.flow_changes([(b'Douglas Carr', b'on', b' stays off.'), (b'Old pack', b'delete', b' is kept.')])
    row(2)
    save('changes.png')
    # Settings: a section's settings and values, About's facts, a section's page, a setting's page (its values and what
    # the selected one does), the screen saver's.
    start()
    row(2)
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
    # Uninstall (About's last row): what it does, holding m4 (the band), its progress screen (#418: each step's count;
    # a moment between counts holds the bar, no count), its failed end.
    start()
    row(2)
    lib.flow_turn(1, 3)
    lib.flow_turn(2, 4)
    lib.flow_key(KNOB2)
    save('uninstall.png')
    lib.flow_hold(M4, 1)
    for ms in range(0, 700, 100):
        lib.flow_hold_step(ms)
    save('uninstall-hold.png')
    lib.flow_hold(M4, 0)
    lib.mods_reset()
    for name, line, step, part, parts, done, total, unit in (
        ('uninstall-1-check.png', b'Checking OP-XY 1.2.1', 1, 0, 1, 1 * MIB, 2_700_000, 2),
        ('uninstall-2-content.png', b'Restoring OP-XY 1.2.1 content', 2, 0, 2, 120, 400, 1),
        ('uninstall-2-check-content.png', b'Checking OP-XY 1.2.1 content', 2, 1, 2, 40 * MIB, 125_791_215, 2),
        ('uninstall-3-restore.png', b'Restoring OP-XY 1.2.1', 3, 1, 3, 2 * MIB, 2_700_000, 2),
        ('uninstall-3-publish.png', b'Publishing OP-XY 1.2.1', 3, 3, 3, 0, 0, 0),
        ('uninstall-4-write.png', b'Installing OP-XY 1.2.1', 4, 1, 2, 0, 2_700_000, 2),
        ('uninstall-5-list.png', b'Removing XY Forever files', 5, 0, 1, 0, 0, 1),
        ('uninstall-5-remove.png', b'Removing XY Forever files', 5, 0, 1, 84, 212, 1),
        ('uninstall-5-restart.png', b'Restarting into OP-XY 1.2.1', 5, 1, 1, 0, 0, 0),
    ):
        lib.mods_uninstall(line, step, part, parts, done, total, unit, 0)
        mods_save(name)
    lib.ui_render_lines_back(fb, b'uninstall failed', b'OS differs from OP-XY 1.2.1', b'back')
    keep('uninstall-failed.png')
    # A plan's progress screen (#418, the "E - Dots" design): one step (no "step n of N") early, in the middle,
    # nearly done; a plan's step; the first start's; saving settings (its record: "0 of 1"), alone and as a plan's last
    # step; an import before it knows its files ("0 of ..."), then counting, then STOP pressed (the orange line).
    for name, title, plan, done, total in (
        ('progress-1-early.png', b'Installing content', 0, 48, 400),
        ('progress-2-middle.png', b'Installing content', 0, 200, 400),
        ('progress-3-nearly-done.png', b'Installing content', 0, 372, 400),
        ('progress-4-step-2-of-3.png', b'Installing content', 2, 120, 400),
    ):
        lib.mods_reset()
        lib.mods_ready(b'', b'')
        lib.mods_saving(0, 1, done, total)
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
    lib.mods_ready(b'', b'')
    lib.mods_saving(0, 0, 0, 0)
    lib.mods_progress_title(b'Checking the OS')
    lib.mods_plan(1, 5)
    lib.mods_count(1 * MIB, 2_700_000, 1, 1)
    lib.mods_progress(1000)
    mods_save('progress-5-first-start.png')
    for name, plan in (('progress-6-saving.png', 0), ('progress-7-saving-step-3-of-3.png', 3)):
        lib.mods_reset()
        lib.mods_ready(b'', b'')
        lib.mods_saving(0, 2, 0, 1)
        lib.mods_progress_title(b'Saving settings')
        lib.mods_plan(plan, 3 if plan else 0)
        lib.mods_progress(3000)
        mods_save(name)
    lib.mods_reset()
    lib.mods_ready(b'', b'')
    lib.mods_saving(0, 0, 0, 0)
    # #418: a plan's steps share the dots by their expected time (xyf_step_times.hpp): dc (226.6 MB) imported, then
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
    # The first start's setup (#412: an OS file's and the content's bytes in MiB; its content packs read: a moment
    # between counts).
    lib.mods_reset()
    lib.mods_ready(b'', b'')
    lib.mods_saving(0, 0, 0, 0)
    for step, title, (done, total, mb, phase), name in (
        (1, b'Checking the OS', (1 * MIB, 2_700_000, 1, 1), 'first-start-1.png'),
        (2, b'Adding firmware to the library', (2 * MIB, 2_700_000, 1, 5), 'first-start-2.png'),
        (3, b'Reading content', (52 * MIB, 125_791_215, 1, 1), 'first-start-3.png'),
        (4, b'Reading content packs', (0, 0, 0, 0), 'first-start-4.png'),
    ):
        lib.mods_progress_title(title)
        lib.mods_plan(step, 5)
        lib.mods_setup_weights(step)  # #418: each step's share its expected time's
        lib.mods_count(done, total, mb, phase)
        lib.mods_counted(0)
        lib.mods_progress(1000 * step)
        mods_save(name)
    lib.mods_saving(0, 2, 0, 1)
    lib.mods_progress_title(b'Saving settings')
    lib.mods_plan(5, 5)
    lib.mods_setup_weights(5)
    lib.mods_progress(6000)
    mods_save('first-start-5.png')
    # The full-screen states: starting the OS, the question (#65), a fault no menu follows, the USB service's lines, B's
    # crash, the screen saver.
    lib.ui_render_starting(fb, b'OP-XY 1.2.1', b'')
    keep('starting.png')
    lib.ui_render_ask(fb)
    keep('ask.png')
    lib.ui_render_lines(fb, b"can't start", b'Internal link lost.', b'Turn the OP-XY off and on.', b'', b'')
    keep('fault.png')
    lib.ui_render_lines(
        fb, b'USB service', b'Installing XY Forever', b'Writing os.ldr', b'', b'connected to a computer.'
    )
    keep('usb-service.png')
    lib.ui_render_crash(fb, 0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003, 0)
    keep('crash.png')
    lib.ui_render_saver(fb, 0, 0)
    keep('saver-1-start.png')
    lib.ui_render_saver(fb, 450, 0)
    keep('saver-2-later.png')
    return cuts


def mods_previews(lib, fb, out):
    """The screens only a build with mods shows (#393: off for launch): home's mods row and SHIFT's safe boot, safe mode,
    its progress screen, a refused key's line, Mod memory pending."""
    out.mkdir(parents=True, exist_ok=True)

    def save(name):
        lib.flow_draw(fb, b'')
        png(out / name, pixels(fb))

    lib.flow_start(1)
    lib.flow_safe(b'Boot without mods', 0)
    lib.flow_home(b'OP-XY 1.2.1', 10, 1 << 1 | 1 << 2, 3)
    lib.flow_turn(1, 2)
    save('home.png')
    lib.flow_hold(SHIFT, 1)
    save('home-shift.png')
    lib.flow_hold(SHIFT, 0)
    lib.flow_safe(b'Restore Open-XY (10 mods)', 1)
    lib.flow_home(b'OP-XY 1.2.1', 10, 1 << 1, 1)
    save('home-safe-mode.png')
    lib.flow_safe(b'', 0)
    lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
    lib.flow_hold(SHIFT, 1)
    lib.flow_key(M4)  # SHIFT + m4 with no mods saved: the line says why
    lib.flow_hold(SHIFT, 0)
    save('home-refused.png')
    lib.mods_reset()
    lib.mods_ready(b'', b'')
    lib.mods_saving(0, 1, 2, 3)
    lib.mods_progress_title(b'Booting without mods')
    lib.mods_progress(1200)
    lib.mods_draw(fb)
    png(out / 'safe-mode-running.png', pixels(fb))
    lib.flow_start(1)
    lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
    lib.flow_settings(3, 1, b'')
    lib.flow_turn(1, -9)
    lib.flow_turn(1, 4)
    lib.flow_key(KNOB1)
    lib.flow_turn(1, 3)
    save('settings-memory-pending.png')


def offline_previews(lib, fb, out):
    """The offline modes' screens (the 5x7 font: the stage-2 and dev builds that keep the first menu)."""
    out.mkdir(parents=True, exist_ok=True)
    lib.ui_render_menu(fb, 0, b'')
    png(out / 'menu.png', pixels(fb))
    lib.ui_render_menu(fb, 3, b'Not available in this build.')
    png(out / 'menu-status.png', pixels(fb))
    lib.ui_render_message(fb)
    png(out / 'info.png', pixels(fb))
    lib.ui_render_crash(fb, 0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003, 1)
    png(out / 'crash.png', pixels(fb))
    lib.ui_render_where(fb, 3)
    png(out / 'where.png', pixels(fb))  # a wait past 500 ms (#114)
    lib.ui_render_library(fb, 3, 7)
    png(out / 'library.png', pixels(fb))
    lib.ui_render_home(fb, 0)
    png(out / 'home-empty.png', pixels(fb))


def stage2_previews(tmp, out):
    """Main stage 2 (ABI 2): the real stage-2 program (target/stage2_menu.cpp)
    run against a scripted stage 1 (tests/stage2_menu_bridge.cpp); each frame
    is what it presents through begin_frame/end_frame."""
    from test_xyf_stage2_menu import PLAY, PLUS, Stage2Program, build_stage2, press

    out.mkdir(parents=True, exist_ok=True)
    p = Stage2Program(build_stage2(tmp, 'preview'))
    p.run(lost=0)
    png(out / 'stage2-1-main.png', pixels(p.fb))
    p.run(press(PLUS) + press(PLAY), lost=4)
    png(out / 'stage2-2-safe-row.png', pixels(p.fb))  # nothing saved: why
    p.run(lost=0, note='Not available in this build.')
    png(out / 'stage2-3-note.png', pixels(p.fb))
    q = Stage2Program(build_stage2(tmp, 'preview-empty'))
    q.run(lost=0, blob=None)
    png(out / 'stage2-4-no-library.png', pixels(q.fb))


if __name__ == '__main__':
    main()
