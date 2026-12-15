"""Render XY Forever screens on the host (same C++ as the device) to PNG.
Usage: uv run tests/ui_preview.py [OUTDIR] (mise run preview)  (default: private/xy-forever/previews). Offline only."""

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


def main():
    if sys.argv[1:2] and sys.argv[1].startswith('-'):
        print(__doc__)
        return
    from xy_forever.paths import PREVIEWS

    out = Path(sys.argv[1]) if sys.argv[1:] else PREVIEWS
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        lib = build()
        fb = framebuffer(lib)
        lib.ui_render_menu(fb, 0, b'')
        png(out / 'menu.png', pixels(fb))
        lib.ui_render_menu(fb, 3, b'Not available in this build.')
        png(out / 'menu-status.png', pixels(fb))
        lib.ui_render_message(fb)
        png(out / 'info.png', pixels(fb))
        lib.ui_render_crash(fb, 0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003, 0)
        png(out / 'crash.png', pixels(fb))  # #187: in the frame (the offline modes keep the 5x7 one)
        lib.ui_render_where(fb, 3)
        png(out / 'where.png', pixels(fb))  # a wait past 500 ms (#114)
        lib.ui_render_library(fb, 3, 7)
        png(out / 'library.png', pixels(fb))
        lib.ui_render_home(fb, 0)
        png(out / 'home-empty.png', pixels(fb))
        # Menu flow driven through the device state machine and view. #187: home in the redesigned frame: its rows
        # and values, the orange dots and the changes count, SHIFT's labels, safe mode, storage starting, no firmware.
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
        lib.flow_draw(fb, b'')
        png(out / 'flow-1-main.png', pixels(fb))
        lib.flow_safe(b'Boot without mods', 0)
        lib.flow_home(b'OP-XY 1.2.1', 10, 1 << 1 | 1 << 2, 3)  # content and mods change: 3 changes
        lib.flow_turn(1, 2)
        lib.flow_draw(fb, b'')
        png(out / 'flow-1b-changes.png', pixels(fb))
        lib.flow_hold(55, 1)
        lib.flow_draw(fb, b'')
        png(out / 'flow-1c-shift.png', pixels(fb))
        lib.flow_hold(55, 0)
        lib.flow_safe(b'Restore Open-XY (10 mods)', 1)
        lib.flow_home(b'OP-XY 1.2.1', 10, 1 << 1, 1)
        lib.flow_draw(fb, b'')
        png(out / 'flow-2-safe-mode.png', pixels(fb))
        lib.flow_safe(b'', 0)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
        lib.flow_storage(4)  # 193: checking (a full scan)
        lib.flow_draw(fb, b'Checking storage')
        png(out / 'flow-2b-storage.png', pixels(fb))
        lib.flow_storage(1)
        lib.flow_hold(55, 1)
        lib.flow_key(9)  # SHIFT + m4 with no mods saved: the line says why
        lib.flow_hold(55, 0)
        lib.flow_draw(fb, b'')
        png(out / 'flow-2c-note.png', pixels(fb))
        lib.flow_start(2)
        lib.flow_draw(fb, b'')
        png(out / 'flow-2d-no-firmware.png', pixels(fb))
        # #187: Firmware (base . running / boots next; a picked base, #188: what it turns off), a base's own page, and
        # Changes with its hold band (m4 held undoes a row).
        lib.flow_start(1)
        lib.flow_bases(2, 1, 3)
        lib.flow_differ(1)  # #407: the first start found OS 1.2.1's content changed
        lib.flow_key(10)
        lib.flow_draw(fb, b'')
        png(out / 'flow-2e-firmware.png', pixels(fb))
        lib.flow_turn(1, -1)  # OS 1.2.1's own page: its content as the first start found it
        lib.flow_key(10)
        lib.flow_draw(fb, b'')
        png(out / 'flow-2f-firmware-base.png', pixels(fb))
        lib.flow_key(6)
        lib.flow_key(6)
        lib.flow_changes([(b'Douglas Carr', b'delete', b' is kept.'), (b'Acid Rain', b'on', b' stays off.')])
        lib.flow_turn(1, 3)
        lib.flow_key(10)
        lib.flow_draw(fb, b'')
        png(out / 'flow-2g-changes.png', pixels(fb))
        # #25, #197: Boot without mods (SHIFT + m4, at once): the progress screen, drawn from home (never the Mods page).
        lib.mods_reset()
        lib.mods_ready(b'', b'')
        lib.mods_saving(0, 1, 2, 3)
        lib.mods_progress_title(b'Booting without mods')
        lib.mods_progress_head(b'Booting without mods')
        lib.mods_progress(1200)
        lib.mods_draw(fb)
        png(out / 'flow-3b-safe-mode-running.png', pixels(fb))
        # #187: the full-screen states: a plan's step (applying changes, step 2 of 4), the first start's, the screen
        # left for the OS, the question band (#65), a fault no menu follows, the USB service's lines.
        lib.mods_reset()
        lib.mods_ready(b'', b'')
        lib.mods_saving(0, 0, 0, 0)
        lib.mods_progress_head(b'Applying changes')
        lib.mods_progress_title(b'Unpacking Acid Rain')
        lib.mods_plan_step(2, 4, 120, 400)
        lib.mods_progress(3000)
        lib.mods_draw(fb)
        png(out / 'flow-3c-applying.png', pixels(fb))
        lib.mods_progress_head(b'First start')
        lib.mods_progress_title(b'Copying the OS')
        lib.mods_plan_step(2, 5, 0, 0)
        lib.mods_progress(6000)
        lib.mods_draw(fb)
        png(out / 'flow-3d-first-start.png', pixels(fb))
        # #418: the uninstall's progress screen (step 1: the official OS read, in MB; step 2 by time) and its failed end.
        lib.mods_reset()
        lib.mods_uninstall(b'Checking official OS 1.2.1', 1, 0, 1, 3 << 20, 8 << 20, 0)
        lib.mods_draw(fb)
        png(out / 'uninstall-1-running.png', pixels(fb))
        lib.mods_uninstall(b'Restoring official content', 2, 0, 2, 0, 0, 4000)
        lib.mods_draw(fb)
        png(out / 'uninstall-2-content.png', pixels(fb))
        lib.ui_render_lines_back(fb, b'uninstall failed', b'OS differs from stock 1.2.1', b'back')
        png(out / 'uninstall-3-failed.png', pixels(fb))
        lib.ui_render_starting(fb, b'OP-XY 1.2.1', b'')
        png(out / 'starting.png', pixels(fb))
        lib.ui_render_ask(fb)
        png(out / 'ask.png', pixels(fb))
        lib.ui_render_lines(fb, b"can't start", b'Internal link lost.', b'Turn the OP-XY off and on.', b'', b'')
        png(out / 'fault.png', pixels(fb))
        lib.ui_render_lines(
            fb, b'USB service', b'Installing XY Forever', b'Writing os.ldr', b'', b'connected to a computer.'
        )
        png(out / 'usb-service.png', pixels(fb))
        # #187: Settings (section . setting . value), About's facts, a section's page, a setting's page (its values and
        # the line on what the selected one does) and Mod memory pending (its dot).
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
        lib.flow_settings(2, 0, b'')
        lib.flow_settings_rows(1, 0, 0)
        lib.flow_turn(1, 4)  # #187: Settings, then knob 1's push
        lib.flow_key(10)
        lib.flow_turn(1, 1)
        lib.flow_draw(fb, b'')
        png(out / 'flow-4-settings.png', pixels(fb))
        lib.flow_turn(1, 3)
        lib.flow_draw(fb, b'')
        png(out / 'flow-5-about.png', pixels(fb))
        lib.flow_turn(1, -3)
        lib.flow_key(10)
        lib.flow_draw(fb, b'')
        png(out / 'flow-6-section.png', pixels(fb))
        lib.flow_key(10)
        lib.flow_draw(fb, b'')
        png(out / 'flow-7-setting.png', pixels(fb))
        lib.flow_key(6)
        lib.flow_key(6)
        lib.flow_turn(1, 2)
        lib.flow_settings(3, 1, b'')
        lib.flow_draw(fb, b'')
        png(out / 'flow-8-memory-pending.png', pixels(fb))
        lib.flow_settings(2, 0, b'')
        lib.flow_turn(1, -1)  # #315: the screen saver's page
        lib.flow_key(11)
        lib.flow_draw(fb, b'')
        png(out / 'flow-9-screen-saver.png', pixels(fb))
        lib.ui_render_saver(fb, 0, 0)
        png(out / 'saver-1-start.png', pixels(fb))
        lib.ui_render_saver(fb, 450, 0)
        png(out / 'saver-2-later.png', pixels(fb))
        stage2_previews(tmp, out / 'stage2')
    print('\n'.join(str(p) for p in sorted(out.glob('**/*.png'))))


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
